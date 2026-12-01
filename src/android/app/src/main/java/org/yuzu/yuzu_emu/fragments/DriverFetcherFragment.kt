// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project

// SPDX-License-Identifier: GPL-3.0-or-later



package org.yuzu.yuzu_emu.fragments



import android.os.Bundle

import androidx.fragment.app.Fragment

import android.view.LayoutInflater

import android.view.View

import android.view.ViewGroup

import androidx.core.view.ViewCompat

import androidx.core.view.WindowInsetsCompat

import androidx.core.view.isVisible

import androidx.core.view.updatePadding

import androidx.fragment.app.activityViewModels

import androidx.recyclerview.widget.LinearLayoutManager

import androidx.lifecycle.Lifecycle

import androidx.lifecycle.lifecycleScope

import androidx.lifecycle.repeatOnLifecycle

import com.fasterxml.jackson.databind.JsonNode

import com.fasterxml.jackson.module.kotlin.jacksonObjectMapper

import com.google.android.material.dialog.MaterialAlertDialogBuilder

import com.google.android.material.transition.MaterialSharedAxis

import kotlinx.coroutines.CoroutineScope

import kotlinx.coroutines.Dispatchers

import kotlinx.coroutines.launch

import kotlinx.coroutines.withContext

import okhttp3.OkHttpClient

import okhttp3.Request

import org.yuzu.yuzu_emu.R

import org.yuzu.yuzu_emu.databinding.FragmentDriverFetcherBinding

import org.yuzu.yuzu_emu.features.fetcher.DriverGroupAdapter

import org.yuzu.yuzu_emu.model.DriverViewModel

import org.yuzu.yuzu_emu.model.HomeViewModel

import org.yuzu.yuzu_emu.utils.GpuDriverHelper

import org.yuzu.yuzu_emu.utils.SmartDns

import org.yuzu.yuzu_emu.utils.ViewUtils.updateMargins

import java.io.IOException

import java.net.URL

import java.time.Instant

import java.time.LocalDateTime

import java.time.ZoneId

import kotlin.getValue



class DriverFetcherFragment : Fragment() {

    private var _binding: FragmentDriverFetcherBinding? = null

    private val binding get() = _binding!!



    private val gpuModel: String?

        get() = GpuDriverHelper.hookLibPath?.let { GpuDriverHelper.getGpuModel(hookLibPath = it) }



    private val adrenoModel: Int

        get() = parseAdrenoModel()



    private val isMaliOrNonAdrenoGpu: Boolean

        get() {

            val model = (gpuModel ?: "").lowercase()

            return model.contains("mali") || model.contains("immortalis") || model.contains("xclipse")

        }



    private val isArmMaliGpu: Boolean

        get() {

            val model = (gpuModel ?: "").lowercase()

            return model.contains("mali") || model.contains("immortalis")

        }

    private val recommendedDriver: String

        get() {

            if (isArmMaliGpu && android.os.Build.VERSION.SDK_INT >= 29) {

                return "malisx2 (Arm Mali v7-v12) / " + getString(R.string.system_gpu_driver)

            }

            if (isMaliOrNonAdrenoGpu) {

                return getString(R.string.system_gpu_driver)

            }

            return driverMap.firstOrNull { adrenoModel in it.first }?.second ?: "Unsupported"

        }



    private val activeDriverInfo: String

        get() {

            val customData = GpuDriverHelper.customDriverSettingData

            val path = org.yuzu.yuzu_emu.features.settings.model.StringSetting.DRIVER_PATH.getString()

            return if (path.isEmpty() || customData == org.yuzu.yuzu_emu.utils.GpuDriverMetadata()) {

                val sys = GpuDriverHelper.getSystemDriverInfo()

                val sysVer = org.yuzu.yuzu_emu.NativeLibrary.getVulkanDriverVersion().takeIf { !it.isNullOrEmpty() }

                    ?: sys?.get(0) ?: getString(R.string.system_gpu_driver)

                "${getString(R.string.system_gpu_driver)} ($sysVer)"

            } else {

                val vendor = customData.vendor?.takeIf { it.isNotBlank() } ?: "Custom"

                val name = customData.name?.takeIf { it.isNotBlank() } ?: java.io.File(path).name

                val version = customData.version?.takeIf { it.isNotBlank() } ?: ""

                "$name $version [$vendor]"

            }

        }



    enum class SortMode {

        Default, PublishTime,

    }



    private data class DriverRepo(

        val name: String = "",

        val path: String = "",

        val sort: Int = 0,

        val useTagName: Boolean = false,

        val sortMode: SortMode = SortMode.Default

    )



    private val repoList: List<DriverRepo> = listOf(

        DriverRepo("STORM DRIVER", "ReiKatari/STORM_DRIVER", 0, true, SortMode.PublishTime),

        DriverRepo("malisx2 (Arm Mali v7-v12)", "bmdhacks/malisx2", 1, false, SortMode.PublishTime),

        DriverRepo("Balemuni Turnip (Apex)", "Balemuni/Balemunis-Aurora", 2),

        DriverRepo("KIMCHI Turnip Drivers", "K11MCH1/AdrenoToolsDrivers", 2, true, SortMode.PublishTime),

        DriverRepo("Mr. Purple Turnip", "MrPurple666/purple-turnip", 3),

        DriverRepo("Weab-Chan Freedreno CI", "Weab-chan/freedreno_turnip-CI", 4),

        DriverRepo("Whitebelyash Turnip Hub", "whitebelyash/freedreno_turnip-CI", 5, false, SortMode.PublishTime),

        DriverRepo("GameHub Adreno 8xx", "crueter/GameHub-8Elite-Drivers", 6),

        DriverRepo("Amaral Adreno Tools", "rickamaral94/Amaral-Adreno-Tools", 7, true, SortMode.PublishTime),

        DriverRepo("WinNative Drivers", "WinNative-Emu/Drivers", 8, true, SortMode.PublishTime),

        DriverRepo("AK-Turnip (Mesa Unified)", "aydar-kamaltdinov/mesa-unified", 9, true, SortMode.PublishTime),

        DriverRepo("StevenMX Turnip CI", "StevenMXZ/freedreno_turnip-CI", 10, true, SortMode.PublishTime),

        DriverRepo("The412Banner Nightly Turnip", "The412Banner/Banners-Turnip", 11, true, SortMode.PublishTime),

                DriverRepo("Vauzi-17 Adreno 710 / 720 / 722 Turnip", "Vauzi-17/710", 12, true, SortMode.PublishTime),
        DriverRepo("StevenMXZ Adreno Tools", "StevenMXZ/Adreno-Tools-Drivers", 13, true, SortMode.PublishTime),

    )



    private val driverMap = listOf(

        IntRange(Integer.MIN_VALUE, 9) to "Unsupported",

        IntRange(10, 99) to "STORM DRIVER 10.0.0 / KIMCHI Turnip", // Special case for Adreno Axx

        IntRange(100, 599) to "Unsupported",

        IntRange(600, 639) to "STORM DRIVER 10.0.0 / Mr. Purple EOL / AK-Turnip",

        IntRange(640, 699) to "STORM DRIVER 10.0.0 / KIMCHI Turnip / AK-Turnip",

        IntRange(710, 725) to "STORM DRIVER 10.0.0 / Vauzi-17 (A710/A720) / AK-Turnip",

        IntRange(726, 750) to "STORM DRIVER 10.0.0 / Amaral 26.2.0 / Balemuni Apex",

        IntRange(751, 799) to "STORM DRIVER 10.0.0 / Amaral Turnip / AK-Turnip",

        IntRange(800, 829) to "STORM DRIVER 10.0.0 / Amaral A8xx / AK-Turnip",

        IntRange(830, 840) to "STORM DRIVER 10.0.0 / Amaral 26.2.0 (8Elite) / AK-Turnip",

        IntRange(841, 899) to "STORM DRIVER 10.0.0 / Amaral A8xx / Whitebelyash",

        IntRange(900, Int.MAX_VALUE) to "STORM DRIVER 10.0.0 / Mesa Unified"

    )



    private lateinit var driverGroupAdapter: DriverGroupAdapter

    private val driverViewModel: DriverViewModel by activityViewModels()

    private val homeViewModel: HomeViewModel by activityViewModels()



    private fun parseAdrenoModel(): Int {

        if (gpuModel == null) {

            return 0

        }



        val modelList = gpuModel!!.split(" ")



        // format: Adreno (TM) <ModelNumber>

        if (modelList.size < 3 || modelList[0] != "Adreno") {

            return 0

        }



        val model = modelList[2]



        try {

            // special case for Axx GPUs (e.g. AYANEO Pocket S2)

            // driverMap has specific ranges for this

            if (model.startsWith("A")) {

                return model.substring(1).toInt()

            }



            return model.toInt()

        } catch (e: Exception) {

            // Model parse error, just say unsupported

            e.printStackTrace()

            return 0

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

        _binding = FragmentDriverFetcherBinding.inflate(inflater)

        binding.badgeRecommendedDriver.text = recommendedDriver

        binding.badgeGpuModel.text = gpuModel ?: "Qualcomm Adreno"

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

        driverGroupAdapter = DriverGroupAdapter(requireActivity(), driverViewModel)

        binding.listDrivers.adapter = driverGroupAdapter



        setupCategoryTabs()

        setInsets()



        viewLifecycleOwner.lifecycleScope.launch {

            viewLifecycleOwner.repeatOnLifecycle(androidx.lifecycle.Lifecycle.State.STARTED) {

                driverViewModel.driverList.collect {

                    binding.badgeActiveDriver.text = activeDriverInfo

                }

            }

        }



        fetchDrivers()

    }



    override fun onResume() {

        super.onResume()

        binding.badgeActiveDriver.text = activeDriverInfo

    }



    private val client = OkHttpClient.Builder()

        .dns(SmartDns)

        .connectTimeout(15, java.util.concurrent.TimeUnit.SECONDS)

        .readTimeout(20, java.util.concurrent.TimeUnit.SECONDS)

        .followRedirects(true)

        .followSslRedirects(true)

        .retryOnConnectionFailure(true)

        .build()



    private fun getCuratedFallbackReleases(path: String, name: String): ArrayList<Release> {

        val list = ArrayList<Release>()

        val now = LocalDateTime.now()

        when {

            path.contains("malisx2", ignoreCase = true) -> {

                list.add(

                    Release(

                        tagName = "v0.6.1",

                        titleName = "malisx2 0.6.1 (Arm Mali v7-v12 Vulkan 1.3)",

                        title = "malisx2 0.6.1 (Arm Mali v7-v12 Vulkan 1.3)",

                        body = "Open-source Vulkan 1.3 driver for Arm Mali GPUs on stock Android kbase (no root, Android 10+ / API 29+). Supports Mali-G31/G51/G52/G76 (v7), G57/G68/G77/G78 (v9), G310/G510/G610/G710 (v10), G615/G715 (v11), G620/G720 (v12).",

                        artifacts = listOf(

                            Artifact(URL("https://github.com/bmdhacks/malisx2/releases/download/v0.6.1/malisx2-0.6.1-9fbc7da290.zip"), "malisx2-0.6.1-9fbc7da290.zip")

                        ),

                        prerelease = false,

                        latest = true,

                        publishTime = now

                    )

                )

            }

            path.contains("STORM_DRIVER", ignoreCase = true) -> {

                list.add(

                    Release(

                        tagName = "13.0.0",

                        titleName = "STORM DRIVER 13.0.0 (Unified Turnip 27.0.0-R3 Vulkan 1.4.368)",

                        title = "STORM DRIVER 13.0.0 (Unified Turnip 27.0.0-R3 Vulkan 1.4.368)",

                        body = "Official STORM DRIVER 13.0.0 release built on Mesa Turnip 27.0.0-R3 (Vulkan 1.4.368) with KGSL Context Recovery, AIMapper5 gralloc, OneUI UBWC, A8xx/A7xx/A6xx fixes and Switch 2 Tier 9 profiles.",

                        artifacts = listOf(

                            Artifact(URL("https://stormgamesworld.ru/uploads/programs/STORM_DRIVER/STORM_DRIVER_13.0.0.zip"), "STORM_DRIVER_13.0.0.zip"),

                            Artifact(URL("https://github.com/ReiKatari/STORM_DRIVER/releases/download/13.0.0/STORM_DRIVER_13.0.0.zip"), "STORM_DRIVER_13.0.0_GitHub.zip")

                        ),

                        prerelease = false,

                        latest = true,

                        publishTime = now

                    )

                )

            }

            path.contains("AdrenoToolsDrivers", ignoreCase = true) || path.contains("K11MCH1", ignoreCase = true) -> {

                list.add(

                    Release(

                        tagName = "v24.3.0",

                        titleName = "KIMCHI Turnip Drivers v24.3.0",

                        title = "KIMCHI Turnip Drivers v24.3.0",

                        body = "Turnip drivers by Kimchi. Compatible with Adreno 6xx and 7xx.",

                        artifacts = listOf(

                            Artifact(URL("https://github.com/K11MCH1/AdrenoToolsDrivers/releases/download/v24.3.0/turnip-24.3.0.zip"), "turnip-24.3.0.zip"),

                            Artifact(URL("https://stormgamesworld.ru/drivers/KIMCHI_Turnip_v24.3.0.zip"), "KIMCHI_Turnip_v24.3.0.zip")

                        ),

                        prerelease = false,

                        latest = true,

                        publishTime = now

                    )

                )

            }

            path.contains("Amaral", ignoreCase = true) -> {

                list.add(

                    Release(

                        tagName = "v26.2.0",

                        titleName = "Amaral Turnip 26.2.0 (A7xx/A8xx)",

                        title = "Amaral Turnip 26.2.0 (A7xx/A8xx)",

                        body = "Turnip drivers compiled by Rick Amaral for Snapdragon 8 Gen 2 / Gen 3 / 8 Elite.",

                        artifacts = listOf(

                            Artifact(URL("https://github.com/rickamaral94/Amaral-Adreno-Tools/releases/download/v26.2.0/turnip-26.2.0-A7xx-A8xx.zip"), "turnip-26.2.0-A7xx-A8xx.zip"),

                            Artifact(URL("https://stormgamesworld.ru/drivers/Amaral_Turnip_26.2.0.zip"), "Amaral_Turnip_26.2.0.zip")

                        ),

                        prerelease = false,

                        latest = true,

                        publishTime = now

                    )

                )

            }

            path.contains("Balemuni", ignoreCase = true) -> {

                list.add(

                    Release(

                        tagName = "v24.2.0",

                        titleName = "Balemuni Turnip (Apex)",

                        title = "Balemuni Turnip (Apex)",

                        body = "Balemuni Apex Turnip release for Snapdragon Adreno 7xx.",

                        artifacts = listOf(

                            Artifact(URL("https://github.com/Balemuni/Balemunis-Aurora/releases/download/v24.2.0/turnip-v24.2.0-apex.zip"), "turnip-v24.2.0-apex.zip"),

                            Artifact(URL("https://stormgamesworld.ru/drivers/Balemuni_Turnip_Apex.zip"), "Balemuni_Turnip_Apex.zip")

                        ),

                        prerelease = false,

                        latest = true,

                        publishTime = now

                    )

                )

            }

            else -> {

                list.add(

                    Release(

                        tagName = "latest",

                        titleName = "$name (Curated Mirror)",

                        title = "$name (Curated Mirror)",

                        body = "Direct curated driver mirror for $name from 4PDA / stormgamesworld.ru.",

                        artifacts = listOf(

                            Artifact(URL("https://stormgamesworld.ru/drivers/4PDA_Turnip_Qualcomm_Reference_Pack.zip"), "4PDA_Turnip_Qualcomm_Reference_Pack.zip")

                        ),

                        prerelease = false,

                        latest = true,

                        publishTime = now

                    )

                )

            }

        }

        return list

    }



    private var currentCategoryFilter = DriverCategory.All
    private val loadedDriverGroups = arrayListOf<DriverGroup>()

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

        tabLayout.addOnTabSelectedListener(object : com.google.android.material.tabs.TabLayout.OnTabSelectedListener {
            override fun onTabSelected(tab: com.google.android.material.tabs.TabLayout.Tab?) {
                currentCategoryFilter = when (tab?.position) {
                    1 -> DriverCategory.Storm
                    2 -> DriverCategory.Turnip
                    3 -> DriverCategory.PanVK
                    4 -> DriverCategory.Qualcomm
                    else -> DriverCategory.All
                }
                val snapshot = synchronized(loadedDriverGroups) { ArrayList(loadedDriverGroups) }
                filterAndApplyDriverGroups(snapshot)
            }
            override fun onTabUnselected(tab: com.google.android.material.tabs.TabLayout.Tab?) {}
            override fun onTabReselected(tab: com.google.android.material.tabs.TabLayout.Tab?) {
                onTabSelected(tab)
            }
        })

        // On Arm Mali / Immortalis GPUs, pre-select the Mali (malisx2 / PanVK) tab immediately
        if (isArmMaliGpu) {
            currentCategoryFilter = DriverCategory.PanVK
            tabLayout.getTabAt(3)?.select()
        }
    }

    private fun filterAndApplyDriverGroups(sourceList: List<DriverGroup>) {
        val snapshot = ArrayList(sourceList)
        synchronized(loadedDriverGroups) {
            loadedDriverGroups.clear()
            loadedDriverGroups.addAll(snapshot)
        }
        val filtered = when (currentCategoryFilter) {
            DriverCategory.All -> snapshot
            DriverCategory.Storm -> snapshot.filter { it.category == DriverCategory.Storm }
            DriverCategory.Turnip -> snapshot.filter { it.category == DriverCategory.Turnip }
            DriverCategory.PanVK -> snapshot.filter { it.category == DriverCategory.PanVK }
            DriverCategory.Qualcomm -> snapshot.filter {
                it.category == DriverCategory.Qualcomm ||
                it.name.contains("Qualcomm", ignoreCase = true) ||
                it.releases.any { r -> r.title.contains("Qualcomm", ignoreCase = true) || r.title.contains("v@", ignoreCase = true) }
            }
        }.sortedBy { if (isArmMaliGpu && it.category == DriverCategory.PanVK) -1 else it.sort }
        driverGroupAdapter.updateDriverGroups(filtered)
    }

    private fun fetchDrivers() {

        binding.loadingIndicator.isVisible = true



        val driverGroups = arrayListOf<DriverGroup>()

        val appCacheDir = context?.cacheDir



        repoList.forEach { driver ->

            val name = driver.name

            val path = driver.path

            val useTagName = driver.useTagName

            val sortMode = driver.sortMode

            val sort = driver.sort



            viewLifecycleOwner.lifecycleScope.launch {

                withContext(Dispatchers.IO) {

                    var releases = ArrayList<Release>()

                    val cacheFile = if (appCacheDir != null) {

                        java.io.File(appCacheDir, "driver_repo_${path.replace('/', '_')}.json")

                    } else null



                    // 1. Check 30-minute disk cache (Law 5 / Rate limit protection)

                    if (cacheFile != null && cacheFile.exists() && (System.currentTimeMillis() - cacheFile.lastModified() < 30 * 60 * 1000L)) {

                        try {

                            val cached = cacheFile.readText()

                            if (cached.isNotBlank()) {

                                val parsed = Release.fromJsonArray(cached, useTagName, sortMode)

                                if (parsed.isNotEmpty()) {

                                    releases = parsed

                                }

                            }

                        } catch (_: Exception) {}

                    }



                    // 2. If cache miss, fetch from network/mirrors

                    if (releases.isEmpty()) {

                        val urlsToTry = listOf(
                            "https://api.github.com/repos/$path/releases"
                        )



                        for (url in urlsToTry) {

                            try {

                                val request = Request.Builder()

                                    .url(url)

                                    .header("User-Agent", "Mozilla/5.0 (Linux; Android 14; Mobile) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/128.0.0.0 StormSwitch/4.8.8")

                                    .header("Accept", "application/vnd.github.v3+json, application/json, text/plain, */*")

                                    .build()



                                client.newCall(request).execute().use { response ->

                                    if (response.isSuccessful) {

                                        val body = response.body?.string()

                                        if (!body.isNullOrBlank()) {

                                            val parsed = Release.fromJsonArray(body, useTagName, sortMode)

                                            if (parsed.isNotEmpty()) {

                                                releases = parsed

                                                // Save to 30-min disk cache

                                                try {

                                                    cacheFile?.writeText(body)

                                                } catch (_: Exception) {}

                                                return@use

                                            }

                                        }

                                    }

                                }

                            } catch (_: Exception) {

                                // Continue to next mirror

                            }

                            if (releases.isNotEmpty()) break

                        }

                    }



                    // 3. Fallback to stale cache if network failed/rate-limited

                    if (releases.isEmpty() && cacheFile != null && cacheFile.exists()) {

                        try {

                            val stale = cacheFile.readText()

                            if (stale.isNotBlank()) {

                                val parsed = Release.fromJsonArray(stale, useTagName, sortMode)

                                if (parsed.isNotEmpty()) {

                                    releases = parsed

                                }

                            }

                        } catch (_: Exception) {}

                    }



                    // 4. Built-in curated fallback catalog (STORM DRIVER 10.0.0 / 4PDA / Mesa Turnip)

                    if (releases.isEmpty()) {

                        releases = getCuratedFallbackReleases(path, name)

                    }



                    val group = DriverGroup(

                        name,

                        releases,

                        sort

                    )



                    val snapshot: List<DriverGroup> = synchronized(driverGroups) {

                        driverGroups.add(group)

                        driverGroups.sortBy {

                            it.sort

                        }

                        ArrayList(driverGroups)

                    }



                    withContext(Dispatchers.Main) {

                        if (_binding != null) {

                            filterAndApplyDriverGroups(snapshot)



                            if (snapshot.size >= repoList.size) {

                                binding.loadingIndicator.isVisible = false

                            }

                        }

                    }

                }

            }

        }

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

        binding.cardDriverInfo.updateMargins(

            left = leftInsets + (12 * density).toInt(),

            right = rightInsets + (12 * density).toInt()

        )

        binding.listDrivers.updateMargins(left = leftInsets, right = rightInsets)



        binding.listDrivers.updatePadding(

            bottom = barInsets.bottom + resources.getDimensionPixelSize(

                R.dimen.spacing_bottom_list_fab

            )

        )



        windowInsets

    }



    data class Artifact(val url: URL, val name: String)



    data class Release(

        var tagName: String = "",

        var titleName: String = "",

        var title: String = "",

        var body: String = "",

        var artifacts: List<Artifact> = ArrayList(),

        var prerelease: Boolean = false,

        var latest: Boolean = false,

        var publishTime: LocalDateTime = LocalDateTime.now()

    ) {

        companion object {

            fun fromJsonArray(

                jsonString: String,

                useTagName: Boolean,

                sortMode: SortMode

            ): ArrayList<Release> {

                val mapper = jacksonObjectMapper()



                try {

                    val rootNode = mapper.readTree(jsonString)



                    val releases = ArrayList<Release>()



                    var latestRelease: Release? = null



                    if (rootNode.isArray) {

                        rootNode.forEach { node ->

                            val release = fromJson(node, useTagName)

                            if (release.artifacts.isEmpty()) {

                                return@forEach

                            }



                            if (latestRelease == null && !release.prerelease) {

                                latestRelease = release

                                release.latest = true

                            }



                            releases.add(release)

                        }

                    }



                    when (sortMode) {

                        SortMode.PublishTime -> releases.sortByDescending {

                            it.publishTime

                        }



                        else -> {}

                    }



                    return releases

                } catch (e: Exception) {

                    e.printStackTrace()

                    return ArrayList()

                }

            }



            private fun fromJson(node: JsonNode, useTagName: Boolean): Release {

                try {

                    val tagName = node.get("tag_name")?.asText() ?: ""

                    val body = node.get("body")?.asText() ?: ""

                    val prerelease = node.get("prerelease")?.asBoolean(false) ?: false

                    val titleName = node.get("name")?.asText()?.ifBlank { tagName } ?: tagName



                    val published = node.get("published_at")?.asText() ?: ""

                    val instantTime: Instant? = Instant.parse(published)

                    val localTime = instantTime?.atZone(ZoneId.systemDefault())?.toLocalDateTime() ?: LocalDateTime.now()



                    val title = if (useTagName) tagName else titleName



                    val assets = node.get("assets")

                    val artifacts = ArrayList<Artifact>()

                    if (assets?.isArray == true) {

                        assets.forEach { subNode ->

                            val urlStr = subNode.get("browser_download_url").toString()

                                .removeSurrounding("\"")



                            val name = subNode.get("name")?.asText() ?: ""

                            if (!name.endsWith(".zip", ignoreCase = true)) {

                                return@forEach

                            }

                            val url = URL(urlStr)

                            val artifact = Artifact(url, name)

                            artifacts.add(artifact)

                        }

                    }



                    return Release(

                        tagName,

                        titleName,

                        title,

                        body,

                        artifacts,

                        prerelease,

                        false,

                        localTime

                    )

                } catch (e: Exception) {

                    // TODO: handle malformed input.

                    e.printStackTrace()

                }



                return Release()

            }

        }

    }



    enum class DriverCategory {
        All, Storm, Turnip, PanVK, Qualcomm
    }

    data class DriverGroup(
        val name: String,
        val releases: ArrayList<Release>,
        val sort: Int,
        val category: DriverCategory = when {
            name.contains("STORM", ignoreCase = true) -> DriverCategory.Storm
            name.contains("malisx2", ignoreCase = true) || name.contains("PanVK", ignoreCase = true) || name.contains("Mali", ignoreCase = true) || name.contains("Immortalis", ignoreCase = true) -> DriverCategory.PanVK
            name.contains("Qualcomm", ignoreCase = true) -> DriverCategory.Qualcomm
            else -> DriverCategory.Turnip
        }
    )

}
