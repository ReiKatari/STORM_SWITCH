// SPDX-FileCopyrightText: Copyright 2026 STORM SWITCH Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.utils

import com.fasterxml.jackson.databind.JsonNode
import com.fasterxml.jackson.module.kotlin.jacksonObjectMapper
import java.net.URL
import java.time.Instant
import java.time.LocalDateTime
import java.time.ZoneId

/**
 * Single source of truth for Android GPU driver repositories, asset filtering,
 * release JSON parsing, and curated offline fallbacks shared by DriverFetcherFragment
 * and DriverResolver.
 */
object DriverRepositoryCatalog {
    const val CURRENT_STORM_DRIVER_VERSION = "13.0.0"
    const val CURRENT_STORM_DRIVER_FILENAME = "STORM_DRIVER_13.0.0.zip"
    const val CURRENT_MALISX2_VERSION = "0.7.2"
    const val CURRENT_MALISX2_TAG = "v0.7.2"
    const val CURRENT_MALISX2_FILENAME = "malisx2-0.7.2-1a8e3cbe73.zip"
    const val CURRENT_MALISX2_URL =
        "https://github.com/bmdhacks/malisx2/releases/download/v0.7.2/malisx2-0.7.2-1a8e3cbe73.zip"
    const val RELEASES_PER_PAGE = 10

    private val jsonMapper by lazy { jacksonObjectMapper() }

    private val nonAndroidAssetRegex =
        Regex("(?i)(linux|wayland|glibc|winlator|bannerlator|cmod|ludashi)")
    private val gamehubAssetRegex = Regex("(?i)gamehub")
    private val versionVPrefixRegex = Regex("(?i)(^|\\s)v(?=\\d+(?:\\.\\d+)+)")

    enum class DriverCategory {
        All, Storm, Turnip, PanVK, Qualcomm
    }

    enum class SortMode {
        Default, PublishTime
    }

    data class RepoEntry(
        val name: String,
        val path: String,
        val sort: Int,
        val category: DriverCategory,
        val useTagName: Boolean = false,
        val sortMode: SortMode = SortMode.Default
    )

    data class Artifact(val url: URL, val name: String)

    data class Release(
        var tagName: String = "",
        var titleName: String = "",
        var title: String = "",
        var body: String = "",
        var artifacts: List<Artifact> = emptyList(),
        var prerelease: Boolean = false,
        var latest: Boolean = false,
        var publishTime: LocalDateTime = LocalDateTime.now()
    )

    data class DriverGroup(
        val repoPath: String,
        val name: String,
        val releases: List<Release>,
        val sort: Int,
        val category: DriverCategory
    ) {
        val latestPublishTime: LocalDateTime?
            get() = releases.maxByOrNull { it.publishTime }?.publishTime
    }

    val repositories: List<RepoEntry> = listOf(
        RepoEntry(
            name = "STORM DRIVER",
            path = "ReiKatari/STORM_DRIVER",
            sort = 0,
            category = DriverCategory.Storm,
            useTagName = true,
            sortMode = SortMode.PublishTime
        ),
        RepoEntry(
            name = "malisx2 (Arm Mali v7-v12)",
            path = "bmdhacks/malisx2",
            sort = 1,
            category = DriverCategory.PanVK,
            useTagName = false,
            sortMode = SortMode.PublishTime
        ),
        RepoEntry(
            name = "JimVulkan Mali PanVK",
            path = "JimVulkan/mali-panvk",
            sort = 2,
            category = DriverCategory.PanVK,
            useTagName = true,
            sortMode = SortMode.PublishTime
        ),
        RepoEntry(
            name = "FristOneRR PanVK (Mali)",
            path = "FristOneRR/FristOneRR-Panvk-Driver",
            sort = 3,
            category = DriverCategory.PanVK,
            useTagName = true,
            sortMode = SortMode.PublishTime
        ),
        RepoEntry(
            name = "ZenithBlue PanVK kbase (Mali)",
            path = "zenithblue-oss/panvk-kbase-android",
            sort = 4,
            category = DriverCategory.PanVK,
            useTagName = true,
            sortMode = SortMode.PublishTime
        ),
        RepoEntry(
            name = "Amaral Adreno Tools",
            path = "rickamaral94/Amaral-Adreno-Tools",
            sort = 5,
            category = DriverCategory.Turnip,
            useTagName = true,
            sortMode = SortMode.PublishTime
        ),
        RepoEntry(
            name = "The412Banner Nightly Turnip",
            path = "The412Banner/Banners-Turnip",
            sort = 6,
            category = DriverCategory.Turnip,
            useTagName = true,
            sortMode = SortMode.PublishTime
        ),
        RepoEntry(
            name = "StevenMXZ Adreno Tools",
            path = "StevenMXZ/Adreno-Tools-Drivers",
            sort = 7,
            category = DriverCategory.Turnip,
            useTagName = true,
            sortMode = SortMode.PublishTime
        ),
        RepoEntry(
            name = "Mr. Purple Turnip",
            path = "MrPurple666/purple-turnip",
            sort = 8,
            category = DriverCategory.Turnip,
            useTagName = false,
            sortMode = SortMode.PublishTime
        ),
        RepoEntry(
            name = "Nihui Mesa Turnip (Stable)",
            path = "nihui/mesa-turnip-android-driver",
            sort = 9,
            category = DriverCategory.Turnip,
            useTagName = true,
            sortMode = SortMode.PublishTime
        ),
        RepoEntry(
            name = "Vauzi-17 Adreno 710 / 720 / 722 Turnip",
            path = "Vauzi-17/710",
            sort = 10,
            category = DriverCategory.Turnip,
            useTagName = true,
            sortMode = SortMode.PublishTime
        ),
        RepoEntry(
            name = "AK-Turnip (Mesa Unified)",
            path = "aydar-kamaltdinov/mesa-unified",
            sort = 11,
            category = DriverCategory.Turnip,
            useTagName = true,
            sortMode = SortMode.PublishTime
        ),
        RepoEntry(
            name = "WinNative Drivers",
            path = "WinNative-Emu/Drivers",
            sort = 12,
            category = DriverCategory.Turnip,
            useTagName = true,
            sortMode = SortMode.PublishTime
        ),
        RepoEntry(
            name = "Whitebelyash Turnip Hub",
            path = "whitebelyash/AdrenoToolsDrivers",
            sort = 13,
            category = DriverCategory.Turnip,
            useTagName = false,
            sortMode = SortMode.PublishTime
        ),
        RepoEntry(
            name = "Balemuni Turnip (Apex)",
            path = "Balemuni/Balemunis-Aurora",
            sort = 14,
            category = DriverCategory.Turnip,
            useTagName = false,
            sortMode = SortMode.PublishTime
        ),
        RepoEntry(
            name = "KIMCHI Turnip Drivers",
            path = "K11MCH1/AdrenoToolsDrivers",
            sort = 15,
            category = DriverCategory.Turnip,
            useTagName = true,
            sortMode = SortMode.PublishTime
        ),
        RepoEntry(
            name = "GameHub Adreno 8xx (Qualcomm)",
            path = "crueter/GameHub-8Elite-Drivers",
            sort = 16,
            category = DriverCategory.Qualcomm,
            useTagName = true,
            sortMode = SortMode.PublishTime
        ),
        RepoEntry(
            name = "Pipetto AdrenoTools (Qualcomm)",
            path = "Pipetto-crypto/Adrenotools-Drivers",
            sort = 17,
            category = DriverCategory.Qualcomm,
            useTagName = true,
            sortMode = SortMode.PublishTime
        ),
        RepoEntry(
            name = "Weab-Chan Freedreno CI",
            path = "Weab-chan/freedreno_turnip-CI",
            sort = 18,
            category = DriverCategory.Turnip,
            useTagName = false,
            sortMode = SortMode.PublishTime
        )
    )

    fun findByPath(repoPath: String): RepoEntry? =
        repositories.firstOrNull { it.path.equals(repoPath, ignoreCase = true) }

    fun releasesApiUrl(repoPath: String, perPage: Int = RELEASES_PER_PAGE): String =
        "https://api.github.com/repos/$repoPath/releases?per_page=$perPage"

    fun isAndroidDriverAsset(assetName: String, repoPath: String = ""): Boolean {
        if (!assetName.endsWith(".zip", ignoreCase = true)) {
            return false
        }
        if (nonAndroidAssetRegex.containsMatchIn(assetName)) {
            return false
        }
        if (!repoPath.equals("crueter/GameHub-8Elite-Drivers", ignoreCase = true) &&
            gamehubAssetRegex.containsMatchIn(assetName)
        ) {
            return false
        }
        return true
    }

    private fun stripVersionVPrefix(text: String): String =
        text.replace(versionVPrefixRegex, "$1")

    fun parseReleasesJson(
        jsonString: String,
        useTagName: Boolean,
        sortMode: SortMode,
        repoPath: String = ""
    ): ArrayList<Release> {
        return try {
            val rootNode = jsonMapper.readTree(jsonString)
            val releases = ArrayList<Release>()
            var latestRelease: Release? = null

            if (rootNode != null && rootNode.isArray) {
                rootNode.forEach { node ->
                    val release = parseReleaseNode(node, useTagName, repoPath)
                    if (release == null || release.artifacts.isEmpty()) {
                        return@forEach
                    }

                    if (latestRelease == null && !release.prerelease) {
                        latestRelease = release
                        release.latest = true
                    }

                    releases.add(release)
                }
            }

            if (sortMode == SortMode.PublishTime) {
                releases.sortByDescending { it.publishTime }
            }

            releases
        } catch (e: Exception) {
            Log.warning("[DriverRepositoryCatalog] Failed parsing releases for $repoPath: ${e.message}")
            ArrayList()
        }
    }

    private fun parseReleaseNode(
        node: JsonNode,
        useTagName: Boolean,
        repoPath: String
    ): Release? {
        return try {
            val tagName = node.get("tag_name")?.asText().orEmpty()
            val body = node.get("body")?.asText().orEmpty()
            val prerelease = node.get("prerelease")?.asBoolean(false) ?: false
            val rawTitleName = node.get("name")?.asText()?.ifBlank { tagName } ?: tagName
            val titleName = stripVersionVPrefix(rawTitleName)

            val published = node.get("published_at")?.asText().orEmpty()
            val localTime = runCatching {
                if (published.isNotBlank()) {
                    Instant.parse(published).atZone(ZoneId.systemDefault()).toLocalDateTime()
                } else {
                    null
                }
            }.getOrNull() ?: LocalDateTime.now()

            val title = if (useTagName) stripVersionVPrefix(tagName).ifBlank { titleName } else titleName

            val assets = node.get("assets")
            val artifacts = ArrayList<Artifact>()
            if (assets != null && assets.isArray) {
                assets.forEach { subNode ->
                    val name = subNode.get("name")?.asText()?.trim().orEmpty()
                    if (!isAndroidDriverAsset(name, repoPath)) {
                        return@forEach
                    }
                    val urlStr = subNode.get("browser_download_url")?.asText()?.trim().orEmpty()
                    if (urlStr.isBlank()) {
                        return@forEach
                    }
                    val url = runCatching { URL(urlStr) }.getOrNull() ?: return@forEach
                    artifacts.add(Artifact(url, name))
                }
            }

            if (artifacts.isEmpty()) {
                return null
            }

            Release(
                tagName = tagName,
                titleName = titleName,
                title = title,
                body = body,
                artifacts = artifacts,
                prerelease = prerelease,
                latest = false,
                publishTime = localTime
            )
        } catch (e: Exception) {
            Log.warning("[DriverRepositoryCatalog] Skipped malformed release node in $repoPath: ${e.message}")
            null
        }
    }

    fun curatedFallbackReleases(repo: RepoEntry): ArrayList<Release> {
        val list = ArrayList<Release>()
        val now = LocalDateTime.now()
        val path = repo.path
        val name = repo.name

        when {
            path.equals("ReiKatari/STORM_DRIVER", ignoreCase = true) -> {
                list.add(
                    Release(
                        tagName = CURRENT_STORM_DRIVER_VERSION,
                        titleName = "STORM DRIVER $CURRENT_STORM_DRIVER_VERSION (Unified Turnip 27.0.0-R3 Vulkan 1.4)",
                        title = "STORM DRIVER $CURRENT_STORM_DRIVER_VERSION (Unified Turnip 27.0.0-R3 Vulkan 1.4)",
                        body = "Official STORM DRIVER $CURRENT_STORM_DRIVER_VERSION release built on Mesa Turnip 27.0.0-R3 with KGSL Context Recovery, AIMapper5 gralloc, OneUI UBWC, A8xx/A7xx/A6xx fixes and Switch 2 profiles.",
                        artifacts = listOf(
                            Artifact(
                                URL("https://stormgamesworld.ru/uploads/programs/STORM_DRIVER/$CURRENT_STORM_DRIVER_FILENAME"),
                                CURRENT_STORM_DRIVER_FILENAME
                            ),
                            Artifact(
                                URL("https://github.com/ReiKatari/STORM_DRIVER/releases/download/$CURRENT_STORM_DRIVER_VERSION/$CURRENT_STORM_DRIVER_FILENAME"),
                                "STORM_DRIVER_${CURRENT_STORM_DRIVER_VERSION}_GitHub.zip"
                            )
                        ),
                        prerelease = false,
                        latest = true,
                        publishTime = now
                    )
                )
            }

            path.equals("bmdhacks/malisx2", ignoreCase = true) -> {
                list.add(
                    Release(
                        tagName = CURRENT_MALISX2_TAG,
                        titleName = "malisx2 $CURRENT_MALISX2_VERSION (Arm Mali v7-v12 Vulkan 1.3)",
                        title = "malisx2 $CURRENT_MALISX2_VERSION (Arm Mali v7-v12 Vulkan 1.3)",
                        body = "Open-source Vulkan 1.3 driver for Arm Mali GPUs on stock Android kbase (no root, Android 10+ / API 29+). Supports Mali-G31/G51/G52/G76 (v7), G57/G68/G77/G78 (v9), G310/G510/G610/G710 (v10), G615/G715 (v11), G620/G720 (v12).",
                        artifacts = listOf(
                            Artifact(URL(CURRENT_MALISX2_URL), CURRENT_MALISX2_FILENAME)
                        ),
                        prerelease = false,
                        latest = true,
                        publishTime = now
                    )
                )
            }

            path.equals("JimVulkan/mali-panvk", ignoreCase = true) -> {
                list.add(
                    Release(
                        tagName = "v1.7.0",
                        titleName = "Mali PanVK 27.0.0-devel (1.7.0)",
                        title = "Mali PanVK 27.0.0-devel (1.7.0)",
                        body = "Mesa 27.0.0-devel PanVK AdrenoTools driver package for Arm Mali GPUs (v7-v13).",
                        artifacts = listOf(
                            Artifact(
                                URL("https://github.com/JimVulkan/mali-panvk/releases/download/v1.7.0/mali-panvk-27.0.0-devel-r11.zip"),
                                "mali-panvk-27.0.0-devel-r11.zip"
                            )
                        ),
                        prerelease = false,
                        latest = true,
                        publishTime = now
                    )
                )
            }

            path.equals("FristOneRR/FristOneRR-Panvk-Driver", ignoreCase = true) -> {
                list.add(
                    Release(
                        tagName = "v4.0.1",
                        titleName = "PanVK FristOneRR 4.0.1",
                        title = "PanVK FristOneRR 4.0.1",
                        body = "PanVK v4 with Rust Kraid compiler for Arm Mali Bifrost, Valhall, and CSF GPUs.",
                        artifacts = listOf(
                            Artifact(
                                URL("https://github.com/FristOneRR/FristOneRR-Panvk-Driver/releases/download/v4.0.1/PanVK-FristOneRR-v4.0.1.zip"),
                                "PanVK-FristOneRR-v4.0.1.zip"
                            )
                        ),
                        prerelease = false,
                        latest = true,
                        publishTime = now
                    )
                )
            }

            path.equals("zenithblue-oss/panvk-kbase-android", ignoreCase = true) -> {
                list.add(
                    Release(
                        tagName = "panvk-kbase-v26.3.1",
                        titleName = "Mesa PanVK Android 26.3.1",
                        title = "Mesa PanVK Android 26.3.1",
                        body = "Dedicated Android mali_kbase Mesa PanVK driver packaged for AdrenoTools.",
                        artifacts = listOf(
                            Artifact(
                                URL("https://github.com/zenithblue-oss/panvk-kbase-android/releases/download/panvk-kbase-v26.3.1/Mesa-PanVK-Android-v26.3.1-795ca7ff-adrenotools.zip"),
                                "Mesa-PanVK-Android-v26.3.1-795ca7ff-adrenotools.zip"
                            )
                        ),
                        prerelease = false,
                        latest = true,
                        publishTime = now
                    )
                )
            }

            path.equals("K11MCH1/AdrenoToolsDrivers", ignoreCase = true) -> {
                list.add(
                    Release(
                        tagName = "v26.0.0-rc08",
                        titleName = "KIMCHI Turnip 26.0.0-rc08",
                        title = "KIMCHI Turnip 26.0.0-rc08",
                        body = "Mesa Turnip AdrenoTools driver by K11MCH1 for Adreno 6xx, 7xx, and 8xx.",
                        artifacts = listOf(
                            Artifact(
                                URL("https://github.com/K11MCH1/AdrenoToolsDrivers/releases/download/v26.0.0-rc08/Turnip_v26.0.0_R8.zip"),
                                "Turnip_v26.0.0_R8.zip"
                            )
                        ),
                        prerelease = false,
                        latest = true,
                        publishTime = now
                    )
                )
            }

            path.equals("MrPurple666/purple-turnip", ignoreCase = true) -> {
                list.add(
                    Release(
                        tagName = "vturnip_mrpurple_T31v2-toasted.adpkg",
                        titleName = "Mr. Purple Turnip T31v2",
                        title = "Mr. Purple Turnip T31v2",
                        body = "Mr. Purple toasted Mesa Turnip AdrenoTools driver release.",
                        artifacts = listOf(
                            Artifact(
                                URL("https://github.com/MrPurple666/purple-turnip/releases/download/vturnip_mrpurple_T31v2-toasted.adpkg/turnip_mrpurple_T31v2-toasted.adpkg.zip"),
                                "turnip_mrpurple_T31v2-toasted.adpkg.zip"
                            )
                        ),
                        prerelease = false,
                        latest = true,
                        publishTime = now
                    )
                )
            }

            path.equals("nihui/mesa-turnip-android-driver", ignoreCase = true) -> {
                list.add(
                    Release(
                        tagName = "26.3.2",
                        titleName = "Mesa Turnip Android 26.3.2",
                        title = "Mesa Turnip Android 26.3.2",
                        body = "Clean upstream stable Mesa Turnip build for Android AdrenoTools.",
                        artifacts = listOf(
                            Artifact(
                                URL("https://github.com/nihui/mesa-turnip-android-driver/releases/download/26.3.2/mesa-turnip-android-26.3.2.zip"),
                                "mesa-turnip-android-26.3.2.zip"
                            )
                        ),
                        prerelease = false,
                        latest = true,
                        publishTime = now
                    )
                )
            }

            path.equals("rickamaral94/Amaral-Adreno-Tools", ignoreCase = true) -> {
                list.add(
                    Release(
                        tagName = "mesa-27.0.0-devel-v5.9.19.2",
                        titleName = "Amaral Turnip 27.0.0-devel (A7xx/A8xx)",
                        title = "Amaral Turnip 27.0.0-devel (A7xx/A8xx)",
                        body = "Mesa Turnip builds compiled by Rick Amaral for Snapdragon 8 Gen 2, Gen 3, and 8 Elite.",
                        artifacts = listOf(
                            Artifact(
                                URL("https://github.com/rickamaral94/Amaral-Adreno-Tools/releases/download/mesa-27.0.0-devel-v5.9.19.2/turnip_amaral_27.0.0-devel_v5.9.19.2.zip"),
                                "turnip_amaral_27.0.0-devel_v5.9.19.2.zip"
                            )
                        ),
                        prerelease = false,
                        latest = true,
                        publishTime = now
                    )
                )
            }

            path.equals("Balemuni/Balemunis-Aurora", ignoreCase = true) -> {
                list.add(
                    Release(
                        tagName = "V2",
                        titleName = "Balemuni Turnip Apex V2",
                        title = "Balemuni Turnip Apex V2",
                        body = "Balemuni Apex V2 universal Turnip release for Snapdragon Adreno GPUs.",
                        artifacts = listOf(
                            Artifact(
                                URL("https://github.com/Balemuni/Balemunis-Aurora/releases/download/V2/Balemuni_Apex_v2_UNIVERSAL.zip"),
                                "Balemuni_Apex_v2_UNIVERSAL.zip"
                            )
                        ),
                        prerelease = false,
                        latest = true,
                        publishTime = now
                    )
                )
            }

            path.equals("crueter/GameHub-8Elite-Drivers", ignoreCase = true) -> {
                list.add(
                    Release(
                        tagName = "842.8",
                        titleName = "Qualcomm Adreno 842.8",
                        title = "Qualcomm Adreno 842.8",
                        body = "Proprietary Qualcomm Adreno 8xx / Snapdragon 8 Elite driver package.",
                        artifacts = listOf(
                            Artifact(
                                URL("https://github.com/crueter/GameHub-8Elite-Drivers/releases/download/842.8/adreno-driver-842.8.zip"),
                                "adreno-driver-842.8.zip"
                            )
                        ),
                        prerelease = false,
                        latest = true,
                        publishTime = now
                    )
                )
            }

            path.equals("Pipetto-crypto/Adrenotools-Drivers", ignoreCase = true) -> {
                list.add(
                    Release(
                        tagName = "v842.6",
                        titleName = "Qualcomm Adreno 842.6 (8Elite2)",
                        title = "Qualcomm Adreno 842.6 (8Elite2)",
                        body = "Proprietary Qualcomm AdrenoTools driver package for Snapdragon 8 Elite and 8 Elite Gen 5.",
                        artifacts = listOf(
                            Artifact(
                                URL("https://github.com/Pipetto-crypto/Adrenotools-Drivers/releases/download/v842.6/8Elite2-842.6.zip"),
                                "8Elite2-842.6.zip"
                            )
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
                        titleName = name,
                        title = name,
                        body = "$name - STORM GAMES WORLD",
                        artifacts = listOf(
                            Artifact(
                                URL("https://stormgamesworld.ru/drivers/4PDA_Turnip_Qualcomm_Reference_Pack.zip"),
                                "4PDA_Turnip_Qualcomm_Reference_Pack.zip"
                            )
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
}
