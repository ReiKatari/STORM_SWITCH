// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.fragments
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
import androidx.lifecycle.lifecycleScope
import androidx.lifecycle.repeatOnLifecycle
import androidx.preference.PreferenceManager
import androidx.recyclerview.widget.LinearLayoutManager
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

data class StormWorldDlcItem(
    val id: String,
    val name: String,
    val description: String = ""
)

data class StormWorldGameItem(
    val id: Int,
    val title: String,
    val finalTitle: String,
    val version: String,
    val internalVersion: String,
    val serialId: String,
    val size: String,
    val cover: String,
    val fileExists: Boolean,
    val hasFile: Boolean,
    val regions: List<String>,
    val textLangs: List<String>,
    var description: String = "",
    var fileSizeBytes: Long = 0L,
    var realExtension: String = ".nsp",
    var extensionVerified: Boolean = false,
    var isDownloaded: Boolean = false,
    var dlcCount: Int = 0,
    var modCount: Int = 0,
    var isRecommended: Boolean = false,
    val dlcs: MutableList<StormWorldDlcItem> = mutableListOf(),
    val platformName: String = "Nintendo Switch"
) {
    val isSwitch2: Boolean
        get() = platformName.equals("Nintendo Switch 2", ignoreCase = true) ||
                serialId.trim().startsWith("0400", ignoreCase = true)
    val extensionClean: String
        get() = realExtension.removePrefix(".").trim().uppercase(Locale.ROOT).ifEmpty { "NSP" }

    val rawGameId: Int
        get() = if (id >= 10000000) id % 10000000 else if (id < 0) -id else id

    val catalogKey: String
        get() = "${rawGameId}_$extensionClean"

    fun toJson(): JSONObject {
        val obj = JSONObject()
        obj.put("id", id)
        obj.put("title", title)
        obj.put("finalTitle", finalTitle)
        obj.put("version", version)
        obj.put("internalVersion", internalVersion)
        obj.put("serialId", serialId)
        obj.put("size", size)
        obj.put("cover", cover)
        obj.put("fileExists", fileExists)
        obj.put("hasFile", hasFile)
        obj.put("regions", JSONArray(regions))
        obj.put("textLangs", JSONArray(textLangs))
        obj.put("description", description)
        obj.put("fileSizeBytes", fileSizeBytes)
        obj.put("realExtension", realExtension)
        obj.put("extensionVerified", extensionVerified)
        obj.put("dlcCount", dlcCount)
        obj.put("modCount", modCount)
        obj.put("isRecommended", isRecommended)
        obj.put("platformName", platformName)
        return obj
    }

    companion object {
        fun sanitizeEncoding(str: String): String {
            if (str.isEmpty()) return str
            if (!str.contains('Р') && !str.contains('С') && !str.contains('р') && !str.contains("вЂ")) return str
            return try {
                val cp1251 = java.nio.charset.Charset.forName("windows-1251")
                val bytes = str.toByteArray(cp1251)
                val decoded = String(bytes, java.nio.charset.StandardCharsets.UTF_8)
                if (decoded.contains('\uFFFD')) str else decoded
            } catch (_: Exception) {
                str
            }
        }

        private val TITLE_INFO_REGEX = Regex("""\(([0-9][0-9A-Za-z._-]*)\s*-\s*([0-9]{4,})\s*-\s*([0-9A-Fa-f]{16})\)""")
        private val TITLE_INFO_FALLBACK_REGEX = Regex("""\(([0-9][0-9A-Za-z._-]*)\s*-\s*([0-9A-Fa-f]{16})\)""")
        private val MOD_COUNT_REGEX = Regex("""(?:[+(\[{\s]|^)(\d+)m(?:[+)\]}\s]|$)""", RegexOption.IGNORE_CASE)
        private val RUS_MOD_REGEX = Regex("""(?:\bmod\b)|(?:\bмод\b)|русификатор|озвучка""", RegexOption.IGNORE_CASE)
        private val DLC_COUNT_REGEX = Regex("""(?:[+(\[{\s]|^)(\d+)d(?:[+)\]}\s]|$)""", RegexOption.IGNORE_CASE)

        fun extractModCount(str: String): Int {
            return try {
                val m = MOD_COUNT_REGEX.find(str)
                m?.groupValues?.get(1)?.toIntOrNull() ?: if (RUS_MOD_REGEX.containsMatchIn(str)) 1 else 0
            } catch (_: Exception) {
                0
            }
        }

        fun extractDlcCount(str: String): Int {
            return try {
                val m = DLC_COUNT_REGEX.find(str)
                m?.groupValues?.get(1)?.toIntOrNull() ?: if (str.contains("dlc", ignoreCase = true)) 1 else 0
            } catch (_: Exception) {
                0
            }
        }

        fun fromJson(obj: JSONObject): StormWorldGameItem {
            val regList = mutableListOf<String>()
            val regArr = obj.optJSONArray("regions")
            if (regArr != null) {
                for (r in 0 until regArr.length()) regList.add(regArr.optString(r))
            }
            val langList = mutableListOf<String>()
            val langArr = obj.optJSONArray("textLangs")
            if (langArr != null) {
                for (l in 0 until langArr.length()) langList.add(sanitizeEncoding(langArr.optString(l)))
            }
            val rawTitle = sanitizeEncoding(obj.optString("title"))
            val finalTitle = sanitizeEncoding(obj.optString("finalTitle"))
            var version = obj.optString("version").trim().removePrefix("v").removePrefix("V").removePrefix("v.").removePrefix("V.").trim()
            var internalVersion = obj.optString("internalVersion")
            var serialId = obj.optString("serialId")
            var dlcCount = obj.optInt("dlcCount")
            var modCount = obj.optInt("modCount")

            val titleToSearch = if (finalTitle.isNotEmpty()) finalTitle else rawTitle
            val match = TITLE_INFO_REGEX.find(titleToSearch) ?: TITLE_INFO_REGEX.find(rawTitle)
            if (match != null) {
                val gVer = match.groupValues[1].trim()
                val gIntVer = match.groupValues[2].trim()
                val gSerial = match.groupValues[3].trim()
                if (version.isEmpty() || version == "1.0.0") version = gVer
                if (internalVersion.isEmpty() || internalVersion == "0") internalVersion = gIntVer
                if (serialId.isEmpty() || serialId == "-" || serialId == "-") serialId = gSerial
            } else {
                val fallbackMatch = TITLE_INFO_FALLBACK_REGEX.find(titleToSearch) ?: TITLE_INFO_FALLBACK_REGEX.find(rawTitle)
                if (fallbackMatch != null) {
                    val gVer = fallbackMatch.groupValues[1].trim()
                    val gSerial = fallbackMatch.groupValues[2].trim()
                    if (version.isEmpty() || version == "1.0.0") version = gVer
                    if (serialId.isEmpty() || serialId == "-" || serialId == "-") serialId = gSerial
                }
            }

            val lowerSearch = titleToSearch.lowercase(Locale.ROOT)
            if (dlcCount == 0) dlcCount = extractDlcCount(lowerSearch)
            if (modCount == 0) modCount = extractModCount(lowerSearch)

            return StormWorldGameItem(
                id = obj.optInt("id"),
                title = rawTitle,
                finalTitle = finalTitle,
                version = version,
                internalVersion = internalVersion,
                serialId = serialId,
                size = obj.optString("size"),
                cover = obj.optString("cover"),
                fileExists = obj.optBoolean("fileExists", true),
                hasFile = obj.optBoolean("hasFile", true),
                regions = regList,
                textLangs = langList,
                description = let {
                    val d = sanitizeEncoding(obj.optString("description"))
                    if (d == "null" || d.isBlank()) "" else d
                },
                fileSizeBytes = obj.optLong("fileSizeBytes"),
                realExtension = obj.optString("realExtension", ".nsp"),
                extensionVerified = obj.optBoolean("extensionVerified", false),
                dlcCount = dlcCount,
                modCount = modCount,
                isRecommended = obj.optBoolean("isRecommended", false),
                platformName = obj.optString("platformName", "").ifBlank {
                    if (serialId.trim().startsWith("0400", ignoreCase = true)) "Nintendo Switch 2" else "Nintendo Switch"
                }
            )
        }
    }
}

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

    private val allGames = mutableListOf<StormWorldGameItem>()
    private val filteredAndSortedGames = mutableListOf<StormWorldGameItem>()
    private val pagedGames = mutableListOf<StormWorldGameItem>()
    private var currentSortMode = SortMode.TITLE_ASC
    private var selectedPlatformFilter = PlatformFilter.ALL
    private var selectedLanguageFilter = LanguageFilter.ALL
    private var selectedFormatFilter = FormatFilter.ALL
    private var currentPage = 1
    private val pageSize = 25
    private var selectedGame: StormWorldGameItem? = null



    private val httpClient get() = sharedHttpClient


    private fun loadCoverForGame(item: StormWorldGameItem, imageView: android.widget.ImageView) {
        val localGame = gamesViewModel.games.value.firstOrNull { it.programIdHex.equals(item.serialId, ignoreCase = true) }
        if (localGame != null) {
            org.yuzu.yuzu_emu.utils.GameIconUtils.loadGameIcon(localGame, imageView)
            return
        }
        val tid = item.serialId.uppercase(Locale.ROOT)
        val localCoverRes = when (tid) {
            "058E630A38C70000" -> R.drawable.cover_diablo_hellfire
            "9B485EB8" -> R.drawable.cover_gta_v
            "010034B00E14C000" -> R.drawable.cover_tokyo_2020
            else -> null
        }
        if (localCoverRes != null) {
            imageView.setImageResource(localCoverRes)
            return
        }

        val rawCover = when {
            item.cover.isNotBlank() && item.cover.startsWith("http") -> item.cover
            item.cover.isNotBlank() && item.cover.startsWith("/") -> "https://stormgamesworld.ru" + item.cover
            else -> SWITCH_CDN_ICONS[tid] ?: dynamicCoverCache[tid]
        }
        val url = rawCover?.replace(" ", "%20")
        if (!url.isNullOrBlank()) {
            imageView.load(url) {
                crossfade(true)
                placeholder(R.drawable.default_icon)
                error(R.drawable.default_icon)
            }
        } else {
            imageView.setImageResource(R.drawable.default_icon)
            val isHomebrew = item.finalTitle.contains("Homebrew", ignoreCase = true) ||
                             item.title.contains("Homebrew", ignoreCase = true)
            if (isHomebrew) {
                return
            }
            val gameId = item.id
            imageView.tag = gameId
            viewLifecycleOwner.lifecycleScope.launch(Dispatchers.IO) {
                try {
                    var foundImgUrl: String? = null
                    // 1. Strict priority: search by exact Title ID on Nintendo eShop
                    if (tid.length == 16) {
                        val searchByTidUrl = "https://search.nintendo-europe.com/en/select?q=*&fq=application_id_s:${tid.lowercase(Locale.ROOT)}&wt=json"
                        val req = Request.Builder().url(searchByTidUrl).header("User-Agent", "Mozilla/5.0").build()
                        val resp = sharedHttpClient.newCall(req).execute()
                        val body = resp.body?.string().orEmpty()
                        resp.close()
                        if (body.isNotEmpty()) {
                            val json = JSONObject(org.json.JSONTokener(body))
                            val docs = json.optJSONObject("response")?.optJSONArray("docs")
                            if (docs != null && docs.length() > 0) {
                                val doc = docs.getJSONObject(0)
                                foundImgUrl = doc.optString("image_url_sq_s").ifEmpty {
                                    doc.optString("image_url").ifEmpty { doc.optString("image_url_h2x1_s") }
                                }
                            }
                        }
                    }

                    // 2. Fallback: search by clean title with strict title verification
                    if (foundImgUrl.isNullOrEmpty()) {
                        val cleanTitle = (item.title.ifEmpty { item.finalTitle })
                            .replace(Regex("""\([^\)]*\)"""), "")
                            .replace(Regex("""\[[^\]]*\]"""), "")
                            .replace(Regex("""\{[^\}]*\}"""), "")
                            .replace("MOD", "", ignoreCase = true)
                            .trim()
                        if (cleanTitle.length >= 3) {
                            val searchByTitleUrl = "https://search.nintendo-europe.com/en/select?q=${Uri.encode(cleanTitle)}&fq=type:GAME&rows=3&wt=json"
                            val req = Request.Builder().url(searchByTitleUrl).header("User-Agent", "Mozilla/5.0").build()
                            val resp = sharedHttpClient.newCall(req).execute()
                            val body = resp.body?.string().orEmpty()
                            resp.close()
                            if (body.isNotEmpty()) {
                                val json = JSONObject(org.json.JSONTokener(body))
                                val docs = json.optJSONObject("response")?.optJSONArray("docs")
                                if (docs != null) {
                                    for (dIdx in 0 until docs.length()) {
                                        val doc = docs.getJSONObject(dIdx)
                                        val docTitle = doc.optString("title", "")
                                        val match = docTitle.contains(cleanTitle, ignoreCase = true) ||
                                                    cleanTitle.contains(docTitle, ignoreCase = true)
                                        if (match) {
                                            foundImgUrl = doc.optString("image_url_sq_s").ifEmpty {
                                                doc.optString("image_url").ifEmpty { doc.optString("image_url_h2x1_s") }
                                            }
                                            if (!foundImgUrl.isNullOrEmpty()) break
                                        }
                                    }
                                }
                            }
                        }
                    }

                    if (!foundImgUrl.isNullOrEmpty() && foundImgUrl.startsWith("http")) {
                        if (tid.isNotEmpty()) {
                            dynamicCoverCache[tid] = foundImgUrl
                        }
                        withContext(Dispatchers.Main) {
                            if (imageView.tag == gameId) {
                                imageView.load(foundImgUrl) {
                                    crossfade(true)
                                    placeholder(R.drawable.default_icon)
                                    error(R.drawable.default_icon)
                                }
                            }
                        }
                    }
                } catch (_: Exception) {}
            }
        }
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
        StormDesignEngine.applyToViewTree(view, requireContext())
        updateLandscapeLayout(resources.configuration.orientation == android.content.res.Configuration.ORIENTATION_LANDSCAPE)

        androidx.core.view.ViewCompat.setOnApplyWindowInsetsListener(binding.root) { _, insets ->
            val systemBars = insets.getInsets(
                androidx.core.view.WindowInsetsCompat.Type.systemBars() or
                androidx.core.view.WindowInsetsCompat.Type.displayCutout()
            )
            binding.topBar.setPadding(
                binding.topBar.paddingLeft,
                systemBars.top,
                binding.topBar.paddingRight,
                binding.topBar.paddingBottom
            )
            val isLandscape = resources.configuration.orientation == android.content.res.Configuration.ORIENTATION_LANDSCAPE
            if (isLandscape) {
                binding.root.setPadding(systemBars.left, 0, systemBars.right, systemBars.bottom)
            } else {
                binding.root.setPadding(0, 0, 0, systemBars.bottom)
            }
            insets
        }
        binding.root.requestApplyInsets()

        binding.recyclerGames.layoutManager = LinearLayoutManager(requireContext())
        binding.recyclerGames.adapter = GamesAdapter()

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
                        binding.recyclerGames.adapter?.notifyDataSetChanged()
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
            com.google.android.material.dialog.MaterialAlertDialogBuilder(themeContext)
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
                    binding.recyclerGames.adapter?.notifyDataSetChanged()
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
                    binding.textCatalogStatus.text = "${getString(R.string.storm_world_status_available_fmt, allGames.size)} (Switch: $sw1Cnt | Switch 2: $sw2Cnt)"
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

    private fun matchesLanguage(g: StormWorldGameItem, filter: LanguageFilter): Boolean {
        return when (filter) {
            LanguageFilter.ALL -> true
            LanguageFilter.RUS -> {
                val full = "${g.title} ${g.finalTitle} ${g.description}".lowercase(Locale.ROOT)
                val hasTextLang = g.textLangs.any {
                    val l = it.lowercase(Locale.ROOT).trim()
                    l == "ru" || l == "rus" || l == "russian" || l.startsWith("ru-")
                }
                hasTextLang || full.contains("rus") || full.contains("рус") || full.contains("русификатор") || full.contains("озвучка")
            }
            LanguageFilter.ENG -> {
                val full = "${g.title} ${g.finalTitle}".lowercase(Locale.ROOT)
                val hasTextLang = g.textLangs.any {
                    val l = it.lowercase(Locale.ROOT).trim()
                    l == "en" || l == "eng" || l == "english" || l.startsWith("en-")
                }
                hasTextLang || full.contains("eng") || full.contains("english") || g.regions.any { r ->
                    val reg = r.uppercase(Locale.ROOT)
                    reg == "US" || reg == "USA" || reg == "EUR"
                }
            }
            LanguageFilter.MULTI -> {
                g.textLangs.size >= 2 || g.textLangs.any {
                    val l = it.lowercase(Locale.ROOT).trim()
                    l == "multi" || l.contains(",")
                }
            }
            LanguageFilter.INSTALLED -> {
                g.isDownloaded
            }
            LanguageFilter.DLC_OR_MODS -> {
                val full = "${g.title} ${g.finalTitle}".lowercase(Locale.ROOT)
                g.dlcCount > 0 || g.modCount > 0 || g.dlcs.isNotEmpty() ||
                    full.contains("dlc") || full.contains("mod") || full.contains("мод") ||
                    full.contains("дополнение") || full.contains("update") || full.contains("обновление")
            }
        }
    }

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

    private fun matchesFormat(game: StormWorldGameItem, filter: FormatFilter): Boolean {
        return when (filter) {
            FormatFilter.ALL -> true
            FormatFilter.NSP -> game.extensionClean.equals("NSP", ignoreCase = true)
            FormatFilter.NSZ -> game.extensionClean.equals("NSZ", ignoreCase = true)
            FormatFilter.XCI -> game.extensionClean.equals("XCI", ignoreCase = true)
            FormatFilter.XCZ -> game.extensionClean.equals("XCZ", ignoreCase = true)
        }
    }

    private fun filterGames(query: String) {
        val q = query.trim().lowercase(Locale.ROOT)
        filteredAndSortedGames.clear()
        updatePlatformTabsUi()
        for (g in allGames) {
            if (selectedPlatformFilter == PlatformFilter.SWITCH_1 && g.isSwitch2) continue
            if (selectedPlatformFilter == PlatformFilter.SWITCH_2 && !g.isSwitch2) continue
            if (!matchesLanguage(g, selectedLanguageFilter)) continue
            if (!matchesFormat(g, selectedFormatFilter)) continue
            if (q.isNotEmpty()) {
                val matchTitle = g.title.lowercase(Locale.ROOT).contains(q)
                val matchFinal = g.finalTitle.lowercase(Locale.ROOT).contains(q)
                val matchTid = g.serialId.lowercase(Locale.ROOT).contains(q)
                val matchPlat = g.platformName.lowercase(Locale.ROOT).contains(q)
                val matchExt = g.extensionClean.lowercase(Locale.ROOT) == q || g.realExtension.lowercase(Locale.ROOT) == q
                if (!matchTitle && !matchFinal && !matchTid && !matchExt && !matchPlat) continue
            }
            filteredAndSortedGames.add(g)
        }
        applySortAndPagination(resetPage = true)
    }


    private fun applySortAndPagination(resetPage: Boolean = false) {
        when (currentSortMode) {
            SortMode.TITLE_ASC -> filteredAndSortedGames.sortBy { (if (it.title.isNotBlank()) it.title else it.finalTitle).lowercase(Locale.ROOT) }
            SortMode.TITLE_DESC -> filteredAndSortedGames.sortByDescending { (if (it.title.isNotBlank()) it.title else it.finalTitle).lowercase(Locale.ROOT) }
            SortMode.SWITCH2_FIRST -> filteredAndSortedGames.sortWith(
                compareByDescending<StormWorldGameItem> { it.isSwitch2 }
                    .thenBy { (if (it.title.isNotBlank()) it.title else it.finalTitle).lowercase(Locale.ROOT) }
            )
            SortMode.SIZE_DESC -> filteredAndSortedGames.sortByDescending { parseSizeToBytes(it.size) }
            SortMode.SIZE_ASC -> filteredAndSortedGames.sortBy { parseSizeToBytes(it.size) }
            SortMode.RECOMMENDED -> filteredAndSortedGames.sortByDescending { (it.dlcCount * 2 + it.modCount * 3) }
        }

        val totalItems = filteredAndSortedGames.size
        val totalPages = if (totalItems > 0) ((totalItems - 1) / pageSize) + 1 else 1
        if (resetPage) {
            currentPage = 1
        } else {
            currentPage = currentPage.coerceIn(1, totalPages)
        }

        val startIndex = (currentPage - 1) * pageSize
        val endIndex = Math.min(startIndex + pageSize, totalItems)

        pagedGames.clear()
        if (startIndex < totalItems) {
            pagedGames.addAll(filteredAndSortedGames.subList(startIndex, endIndex))
        }

        binding.recyclerGames.adapter?.notifyDataSetChanged()
        binding.textEmpty.isVisible = totalItems == 0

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
                    text = "…"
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
        selectedGame = game
        binding.cardDetailsPanel.isVisible = true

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
        val langsStr = if (game.textLangs.isNotEmpty()) game.textLangs.joinToString(", ") else "Multi"
        binding.detailGameLangs.text = langsStr
        binding.detailGameId.text = if (game.serialId.isNotEmpty()) "ID: ${game.serialId}" else ""
        binding.detailBadgePlatform?.let { badge ->
            if (game.isSwitch2) {
                badge.text = "Nintendo Switch 2"
                badge.backgroundTintList = android.content.res.ColorStateList.valueOf(0x33E60012)
                badge.setTextColor(0xFFFF4D5E.toInt())
            } else {
                badge.text = "Nintendo Switch"
                val pColor = ThemeHelper.getColor(requireContext(), com.google.android.material.R.attr.colorPrimary)
                badge.backgroundTintList = android.content.res.ColorStateList.valueOf(0x2200D2FF)
                badge.setTextColor(pColor)
            }
        }

        if (game.dlcCount > 0) {
            binding.detailGameDlc.isVisible = true
            binding.detailGameDlc.text = "+${game.dlcCount} DLC"
            binding.detailGameDlc.setOnClickListener {
                showDlcDialog(game)
            }
        } else {
            binding.detailGameDlc.isVisible = false
            binding.detailGameDlc.setOnClickListener(null)
        }

        if (game.modCount > 0) {
            binding.detailGameMod.isVisible = true
            binding.detailGameMod.text = "+${game.modCount} MOD"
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
                    .header("User-Agent", "STORM_SWITCH/9.1.0 (Android)")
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
                            .header("User-Agent", "STORM_SWITCH/18.4.10 (Android)")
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
                        binding.recyclerGames.adapter?.notifyDataSetChanged()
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
                        binding.detailGameDlc.text = "+${game.dlcCount} DLC"
                        binding.detailGameDlc.setOnClickListener {
                            showDlcDialog(game)
                        }
                    }
                    if (game.modCount > 0) {
                        binding.detailGameMod.isVisible = true
                        binding.detailGameMod.text = "+${game.modCount} MOD"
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

        com.google.android.material.dialog.MaterialAlertDialogBuilder(ctx)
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
        val ctx = context ?: return "STORM_SWITCH_GAMES"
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

        return "Download/STORM_SWITCH_GAMES"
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
                    binding.recyclerGames.adapter?.notifyDataSetChanged()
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
                    lp.height = ViewGroup.LayoutParams.WRAP_CONTENT
                    lp.weight = 0f
                    lp.marginStart = (12 * density).toInt()
                    lp.marginEnd = (12 * density).toInt()
                    lp.bottomMargin = (8 * density).toInt()
                }
                b.cardDetailsPanel.layoutParams = lp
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
        super.onDestroyView()
        _binding = null
    }

    private inner class GamesAdapter : RecyclerView.Adapter<GamesAdapter.ViewHolder>() {

        inner class ViewHolder(val b: ListItemStormWorldGameBinding) : RecyclerView.ViewHolder(b.root)

        override fun onCreateViewHolder(parent: ViewGroup, viewType: Int): ViewHolder {
            val b = ListItemStormWorldGameBinding.inflate(layoutInflater, parent, false)
            StormDesignEngine.applyToViewTree(b.root, parent.context)
            return ViewHolder(b)
        }

        override fun onBindViewHolder(holder: ViewHolder, position: Int) {
            val item = pagedGames[position]
            val dispTitle = if (item.title.isNotBlank()) item.title else item.finalTitle
            val context = holder.itemView.context
            val primaryColor = ThemeHelper.getColor(context, com.google.android.material.R.attr.colorPrimary)
            val outlineColor = ThemeHelper.getColor(context, com.google.android.material.R.attr.colorOutline)

            holder.b.textGameTitle.text = dispTitle
            holder.b.badgePlatform.isVisible = true
            holder.b.badgePlatform.backgroundTintList = null
            holder.b.badgePlatform.setTextColor(0xFFFFFFFF.toInt())
            if (item.isSwitch2) {
                holder.b.badgePlatform.text = "Nintendo Switch 2"
                holder.b.badgePlatform.setBackgroundResource(R.drawable.badge_platform_switch2)
            } else {
                holder.b.badgePlatform.text = "Nintendo Switch"
                holder.b.badgePlatform.setBackgroundResource(R.drawable.badge_platform_switch1)
            }
            holder.b.badgeGameExtension.text = item.extensionClean
            holder.b.textGameVersion.text = item.version.trim().removePrefix("v").removePrefix("V").trim()
            holder.b.textGameVersion.setTextColor(primaryColor)
            if (item.internalVersion.isNotEmpty()) {
                holder.b.textInternalVersion.isVisible = true
                holder.b.textInternalVersion.text = item.internalVersion
            } else {
                holder.b.textInternalVersion.isVisible = false
            }
            holder.b.textGameSize.text = localizeSizeString(item.size)
            val catalogModLabel = item.textLangs
                .firstOrNull { it.contains("MOD", ignoreCase = true) }
                ?.let { org.yuzu.yuzu_emu.model.Game.extractModTag(it).ifBlank { org.yuzu.yuzu_emu.model.Game.normalizeDashAscii(it) } }
                ?.ifBlank { org.yuzu.yuzu_emu.model.Game.extractModTag(item.finalTitle) }
                ?: org.yuzu.yuzu_emu.model.Game.extractModTag(item.finalTitle)
            val nonModLangs = item.textLangs.filterNot { it.contains("MOD", ignoreCase = true) }
            if (nonModLangs.isNotEmpty()) {
                holder.b.textGameLangs.isVisible = true
                holder.b.textGameLangs.text = nonModLangs.joinToString(", ")
            } else if (catalogModLabel.isEmpty()) {
                holder.b.textGameLangs.isVisible = true
                holder.b.textGameLangs.text = "Multi"
            } else {
                holder.b.textGameLangs.isVisible = false
            }
            holder.b.textGameSerial.text = item.serialId

            if (item.dlcCount > 0) {
                holder.b.textGameDlc.isVisible = true
                holder.b.textGameDlc.text = "+${item.dlcCount} DLC"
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
                holder.b.badgeMod.text = "+${item.modCount} MOD"
                holder.b.badgeMod.setBackgroundResource(R.drawable.badge_mod_catalog)
                holder.b.badgeMod.setTextColor(0xFFF5F3FF.toInt())
            } else {
                holder.b.badgeMod.isVisible = false
            }

            holder.b.badgeRecommended.isVisible = item.isRecommended

            loadCoverForGame(item, holder.b.imageGameCover)

            val activeDlGame = StormDownloadManager.getCurrentGame()
            val isDownloadingThis = StormDownloadManager.isDownloading() &&
                activeDlGame?.id == item.id && activeDlGame.extensionClean == item.extensionClean
            val qPos = StormDownloadManager.queuePosition(item)

            when {
                item.isDownloaded -> {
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
            }

            val isSelected = selectedGame?.id == item.id && selectedGame?.realExtension == item.realExtension
            holder.b.root.strokeColor = if (isSelected) primaryColor else outlineColor
            holder.b.root.strokeWidth = if (isSelected) 2 else 1

            holder.b.root.setOnClickListener {
                val prevSelected = selectedGame
                val prevPos = if (prevSelected != null) {
                    pagedGames.indexOfFirst { it.id == prevSelected.id && it.realExtension == prevSelected.realExtension }
                } else -1
                onGameSelected(item)
                val newPos = holder.bindingAdapterPosition
                if (prevPos >= 0 && prevPos != newPos) {
                    notifyItemChanged(prevPos)
                }
                if (newPos >= 0) {
                    notifyItemChanged(newPos)
                }
            }
        }

        override fun getItemCount(): Int = pagedGames.size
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
        dialogBinding.textDlcDialogBadge.text = "${game.dlcCount} DLC"

        val dlcList = mutableListOf<StormWorldDlcItem>()
        dlcList.addAll(game.dlcs)

        val adapter = DlcAdapter(dlcList)
        dialogBinding.recyclerDlcItems.layoutManager = LinearLayoutManager(requireContext())
        dialogBinding.recyclerDlcItems.adapter = adapter

        if (dlcList.isEmpty() && game.dlcCount > 0) {
            dialogBinding.progressDlcLoading.isVisible = true
            dialogBinding.textDlcEmpty.isVisible = false

            lifecycleScope.launch(Dispatchers.IO) {
                try {
                    val req = Request.Builder()
                        .url("https://stormgamesworld.ru/api/games?id=${game.rawGameId}")
                        .header("User-Agent", "STORM_SWITCH/9.1.0 (Android)")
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
                            dialogBinding.textDlcDialogBadge.text = "${game.dlcCount} DLC"
                        }
                        dlcList.clear()
                        dlcList.addAll(game.dlcs)
                        adapter.notifyDataSetChanged()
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

    private inner class DlcAdapter(
        private val items: List<StormWorldDlcItem>
    ) : RecyclerView.Adapter<DlcAdapter.ViewHolder>() {

        inner class ViewHolder(val b: ListItemStormWorldDlcBinding) : RecyclerView.ViewHolder(b.root)

        override fun onCreateViewHolder(parent: ViewGroup, viewType: Int): ViewHolder {
            val b = ListItemStormWorldDlcBinding.inflate(layoutInflater, parent, false)
            return ViewHolder(b)
        }

        override fun onBindViewHolder(holder: ViewHolder, position: Int) {
            val item = items[position]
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
                holder.b.textDlcId.text = "ID: ${item.id}"
            } else {
                holder.b.textDlcId.isVisible = false
            }
        }

        override fun getItemCount(): Int = items.size
    }

    companion object {
        const val TAG = "StormGamesWorldDialogFragment"
        private const val CATALOG_CACHE_FILE = "storm_world_catalog_cache.json"
        private const val LOCAL_INDEX_CACHE_FILE = "sgw_local_index_v2.json"

        data class LocalGameFile(
            val name: String = "",
            val stem: String = "",
            val extension: String = "",
            val tid: String = "",
            val baseTid: String = "",
            val version: String = "",
            val internalVersion: String = "",
            val modCount: Int = 0,
            val dlcCount: Int = 0,
            val hasRus: Boolean = false,
            val cleanTitle: String = "",
            val addonCount: Int = 0
        )

        data class InstalledLibraryIndex(
            val allFiles: List<LocalGameFile> = emptyList(),
            val installedFormatsByTitleId: Map<String, Set<String>> = emptyMap(),
            val installedFormatsByTitle: Map<String, Set<String>> = emptyMap()
        )

        @Volatile
        var cachedInstalledLibraryIndex: InstalledLibraryIndex? = null
        private val cachedParsedFiles = java.util.concurrent.ConcurrentHashMap<String, LocalGameFile>()

        fun loadDiskInstalledLibraryIndex(context: Context): InstalledLibraryIndex? {
            return try {
                val file = File(context.cacheDir, LOCAL_INDEX_CACHE_FILE)
                if (!file.exists() || file.length() == 0L) return null
                val jsonStr = file.readText(Charsets.UTF_8)
                val root = JSONObject(jsonStr)
                val filesArr = root.optJSONArray("files") ?: return null
                val filesList = ArrayList<LocalGameFile>(filesArr.length())
                for (i in 0 until filesArr.length()) {
                    val obj = filesArr.optJSONObject(i) ?: continue
                    filesList.add(LocalGameFile(
                        name = obj.optString("name"),
                        stem = obj.optString("stem"),
                        extension = obj.optString("ext"),
                        tid = obj.optString("tid"),
                        baseTid = obj.optString("baseTid"),
                        version = obj.optString("ver"),
                        internalVersion = obj.optString("intVer"),
                        modCount = obj.optInt("mod", 0),
                        dlcCount = obj.optInt("dlc", 0),
                        hasRus = obj.optBoolean("rus", false),
                        cleanTitle = obj.optString("title"),
                        addonCount = obj.optInt("addons", 0)
                    ))
                }
                val formatsTid = HashMap<String, HashSet<String>>()
                val formatsTidObj = root.optJSONObject("formatsByTid")
                if (formatsTidObj != null) {
                    val keys = formatsTidObj.keys()
                    while (keys.hasNext()) {
                        val k = keys.next()
                        val arr = formatsTidObj.optJSONArray(k)
                        if (arr != null) {
                            val set = HashSet<String>()
                            for (j in 0 until arr.length()) set.add(arr.optString(j))
                            formatsTid[k] = set
                        }
                    }
                }
                val formatsTitle = HashMap<String, HashSet<String>>()
                val formatsTitleObj = root.optJSONObject("formatsByTitle")
                if (formatsTitleObj != null) {
                    val keys = formatsTitleObj.keys()
                    while (keys.hasNext()) {
                        val k = keys.next()
                        val arr = formatsTitleObj.optJSONArray(k)
                        if (arr != null) {
                            val set = HashSet<String>()
                            for (j in 0 until arr.length()) set.add(arr.optString(j))
                            formatsTitle[k] = set
                        }
                    }
                }
                val idx = InstalledLibraryIndex(filesList, formatsTid, formatsTitle)
                cachedInstalledLibraryIndex = idx
                idx
            } catch (_: Throwable) {
                null
            }
        }

        fun saveDiskInstalledLibraryIndex(context: Context, index: InstalledLibraryIndex) {
            try {
                val root = JSONObject()
                val filesArr = JSONArray()
                index.allFiles.forEach { f ->
                    val obj = JSONObject()
                    obj.put("name", f.name)
                    obj.put("stem", f.stem)
                    obj.put("ext", f.extension)
                    obj.put("tid", f.tid)
                    obj.put("baseTid", f.baseTid)
                    obj.put("ver", f.version)
                    obj.put("intVer", f.internalVersion)
                    obj.put("mod", f.modCount)
                    obj.put("dlc", f.dlcCount)
                    obj.put("rus", f.hasRus)
                    obj.put("title", f.cleanTitle)
                    obj.put("addons", f.addonCount)
                    filesArr.put(obj)
                }
                root.put("files", filesArr)

                val formatsTidObj = JSONObject()
                index.installedFormatsByTitleId.forEach { (k, set) ->
                    val arr = JSONArray()
                    set.forEach { arr.put(it) }
                    formatsTidObj.put(k, arr)
                }
                root.put("formatsByTid", formatsTidObj)

                val formatsTitleObj = JSONObject()
                index.installedFormatsByTitle.forEach { (k, set) ->
                    val arr = JSONArray()
                    set.forEach { arr.put(it) }
                    formatsTitleObj.put(k, arr)
                }
                root.put("formatsByTitle", formatsTitleObj)

                val file = File(context.cacheDir, LOCAL_INDEX_CACHE_FILE)
                val tempFile = File(context.cacheDir, "$LOCAL_INDEX_CACHE_FILE.tmp")
                tempFile.writeText(root.toString(), Charsets.UTF_8)
                tempFile.renameTo(file)
            } catch (_: Throwable) {}
        }

        fun buildInstalledLibraryIndex(ctx: Context): InstalledLibraryIndex {
            val gameDirs = NativeConfig.getGameDirs()
            val allFiles = mutableListOf<LocalGameFile>()
            val installedFormatsByTitleId = HashMap<String, HashSet<String>>()
            val installedFormatsByTitle = HashMap<String, HashSet<String>>()

            fun extractVer(str: String): String {
                return try {
                    val m = Regex("""(?:v|\-|\b)([0-9]+\.[0-9]+(?:\.[0-9]+)*)(?:\b|\]|\))""").find(str)
                    m?.groupValues?.get(1)?.lowercase(Locale.ROOT) ?: ""
                } catch (_: Exception) { "" }
            }

            fun extractInternalVer(str: String): String {
                return try {
                    val m = Regex("""(?:\[v?|\(v?|\bv)([0-9]{4,8})(?:\]|\)|\b)""").find(str)
                    m?.groupValues?.get(1) ?: ""
                } catch (_: Exception) { "" }
            }

            fun recordInstalledFormat(tid: String, baseTid: String, title: String, cleanTitle: String, ext: String) {
                val formatClean = ext.lowercase(Locale.ROOT).removePrefix(".").trim()
                if (formatClean.isNotEmpty()) {
                    if (tid.isNotEmpty() && tid != "0" && tid != "-" && tid != "-") {
                        installedFormatsByTitleId.getOrPut(tid) { HashSet() }.add(formatClean)
                    }
                    if (baseTid.isNotEmpty()) {
                        installedFormatsByTitleId.getOrPut(baseTid) { HashSet() }.add(formatClean)
                    }
                    if (title.isNotEmpty()) {
                        val norm = title.replace(Regex("""[\/:*?"<>|]"""), " ").trim().lowercase(Locale.ROOT)
                        installedFormatsByTitle.getOrPut(norm) { HashSet() }.add(formatClean)
                    }
                    if (cleanTitle.isNotEmpty()) {
                        val normClean = cleanTitle.replace(Regex("""[\/:*?"<>|]"""), " ").trim().lowercase(Locale.ROOT)
                        installedFormatsByTitle.getOrPut(normClean) { HashSet() }.add(formatClean)
                    }
                }
            }

            val installedGames = mutableListOf<org.yuzu.yuzu_emu.model.Game>()
            try {
                if (org.yuzu.yuzu_emu.utils.GameHelper.cachedGameList.isNotEmpty()) {
                    installedGames.addAll(org.yuzu.yuzu_emu.utils.GameHelper.cachedGameList)
                } else {
                    val sp = androidx.preference.PreferenceManager.getDefaultSharedPreferences(ctx.applicationContext)
                    val set = sp.getStringSet(org.yuzu.yuzu_emu.utils.GameHelper.KEY_GAMES, emptySet()) ?: emptySet()
                    set.forEach { jsonStr ->
                        try {
                            installedGames.add(kotlinx.serialization.json.Json.decodeFromString<org.yuzu.yuzu_emu.model.Game>(jsonStr))
                        } catch (_: Throwable) {}
                    }
                }
            } catch (_: Throwable) {}

            installedGames.forEach { gm ->
                val uri = Uri.parse(gm.path)
                val fileName = FileUtil.getFilename(uri).lowercase(Locale.ROOT)
                val ext = (FileUtil.getExtension(uri).ifEmpty { gm.extension }).lowercase(Locale.ROOT).removePrefix(".")
                val rawTid = gm.programIdHex.trim().lowercase(Locale.ROOT)
                val num = rawTid.toULongOrNull(16) ?: 0uL
                val baseTid = if (num != 0uL) (num and 0xFFFFFFFFFFFFE000uL).toString(16).padStart(16, '0').lowercase(Locale.ROOT) else ""
                val cleanName = gm.title.replace(Regex("""[\\/:*?"<>|]"""), " ").trim().lowercase(Locale.ROOT)
                val fullCandidateStr = "$fileName ${gm.title.lowercase(Locale.ROOT)}"
                val modCount = StormWorldGameItem.extractModCount(fullCandidateStr)
                val dlcCount = StormWorldGameItem.extractDlcCount(fullCandidateStr)
                val hasRus = fullCandidateStr.contains("rus") || fullCandidateStr.contains("рус")
                val gmVerClean = gm.version.trim().lowercase(Locale.ROOT).removePrefix("v").trim()
                val gmIntVer = gm.internalVersion.trim().removePrefix("v").trim()
                val finalIntVer = if (gmIntVer.isNotEmpty() && gmIntVer != "0") {
                    gmIntVer
                } else if (gmVerClean.all { it.isDigit() } && gmVerClean.length >= 4) {
                    gmVerClean
                } else {
                    ""
                }
                allFiles.add(
                    LocalGameFile(
                        name = fileName,
                        stem = fileName.substringBeforeLast('.', fileName),
                        extension = ext,
                        tid = rawTid,
                        baseTid = baseTid,
                        version = gmVerClean,
                        internalVersion = finalIntVer,
                        modCount = modCount,
                        dlcCount = dlcCount,
                        hasRus = hasRus,
                        cleanTitle = cleanName,
                        addonCount = gm.addonCount
                    )
                )
                recordInstalledFormat(rawTid, baseTid, gm.title, cleanName, ext)
            }

            fun scanDoc(doc: DocumentFile?, depth: Int) {
                if (doc == null || depth > 2) return
                doc.listFiles()?.forEach { f ->
                    val entryNameLower = f.name.orEmpty().lowercase(Locale.ROOT)
                    if (entryNameLower.contains("rutracker_downloads")) return@forEach
                    if (f.isDirectory) {
                        scanDoc(f, depth + 1)
                    } else if (f.isFile) {
                        val lower = f.name.orEmpty().lowercase(Locale.ROOT)
                        if (lower.endsWith(".nsp") || lower.endsWith(".xci") || lower.endsWith(".nsz") || lower.endsWith(".xcz")) {
                            val cacheKey = "${f.uri}|${f.length()}|${f.lastModified()}"
                            val cached = cachedParsedFiles[cacheKey]
                            if (cached != null) {
                                allFiles.add(cached)
                                recordInstalledFormat(cached.tid, cached.baseTid, cached.cleanTitle, cached.cleanTitle, cached.extension)
                                return@forEach
                            }

                            val ext = lower.substringAfterLast('.', "")
                            val stem = lower.substringBeforeLast('.')
                            val modCount = StormWorldGameItem.extractModCount(lower)
                            val dlcCount = StormWorldGameItem.extractDlcCount(lower)
                            val hasRus = lower.contains("rus") || lower.contains("рус")
                            val tidMatch = Regex("""\b(01[0-9a-f]{14})\b""").find(lower) ?: Regex("""\[([0-9a-f]{16})\]""").find(lower)
                            val rawTid = tidMatch?.groupValues?.get(1)?.lowercase(Locale.ROOT) ?: ""
                            val num = rawTid.toULongOrNull(16) ?: 0uL
                            var baseTid = if (num != 0uL) (num and 0xFFFFFFFFFFFFE000uL).toString(16).padStart(16, '0').lowercase(Locale.ROOT) else ""
                            val (resolvedDispVer, resolvedIntVer) = org.yuzu.yuzu_emu.utils.GameHelper.resolveVersionFromNames(listOf(lower), extractVer(lower), extractInternalVer(lower))
                            var fileVer = resolvedDispVer
                            var fileIntVer = resolvedIntVer
                            var fileTid = rawTid
                            var fileAddonCount = 0

                            val cleanTitleStr = stem.replace(Regex("""[\\/:*?"<>|]"""), " ").trim()
                            val matchingGm = installedGames.firstOrNull { gm ->
                                val gmName = try { File(Uri.decode(gm.path)).name } catch (_: Exception) { "" }
                                gmName.equals(lower, ignoreCase = true) || (cleanTitleStr.length >= 4 && gm.title.contains(cleanTitleStr, ignoreCase = true))
                            }
                            if (matchingGm != null) {
                                if (fileTid.isEmpty()) fileTid = matchingGm.programIdHex.trim().lowercase(Locale.ROOT)
                                if (baseTid.isEmpty()) {
                                    val n = fileTid.toULongOrNull(16) ?: 0uL
                                    if (n != 0uL) baseTid = (n and 0xFFFFFFFFFFFFE000uL).toString(16).padStart(16, '0').lowercase(Locale.ROOT)
                                }
                                if (fileVer.isEmpty() || fileVer == "1.0.0") fileVer = matchingGm.version.trim().lowercase(Locale.ROOT).removePrefix("v").trim()
                                if (fileIntVer.isEmpty()) fileIntVer = matchingGm.internalVersion.trim().removePrefix("v").trim()
                                fileAddonCount = matchingGm.addonCount
                            }

                            val parsed = LocalGameFile(
                                name = lower,
                                stem = stem,
                                extension = ext,
                                tid = fileTid,
                                baseTid = baseTid,
                                version = fileVer,
                                internalVersion = fileIntVer,
                                modCount = modCount,
                                dlcCount = dlcCount,
                                hasRus = hasRus,
                                cleanTitle = cleanTitleStr,
                                addonCount = fileAddonCount
                            )
                            cachedParsedFiles[cacheKey] = parsed
                            allFiles.add(parsed)
                            recordInstalledFormat(fileTid, baseTid, matchingGm?.title ?: cleanTitleStr, cleanTitleStr, ext)
                        }
                    }
                }
            }

            fun scanFile(dir: File, depth: Int) {
                if (depth > 2) return
                dir.listFiles()?.forEach { f ->
                    if (f.name.lowercase(Locale.ROOT).contains("rutracker_downloads") ||
                        f.absolutePath.lowercase(Locale.ROOT).contains("rutracker_downloads")) return@forEach
                    if (f.isDirectory) {
                        scanFile(f, depth + 1)
                    } else if (f.isFile) {
                        val lower = f.name.lowercase(Locale.ROOT)
                        if (lower.endsWith(".nsp") || lower.endsWith(".xci") || lower.endsWith(".nsz") || lower.endsWith(".xcz")) {
                            val cacheKey = "${f.absolutePath}|${f.length()}|${f.lastModified()}"
                            val cached = cachedParsedFiles[cacheKey]
                            if (cached != null) {
                                allFiles.add(cached)
                                recordInstalledFormat(cached.tid, cached.baseTid, cached.cleanTitle, cached.cleanTitle, cached.extension)
                                return@forEach
                            }

                            val ext = lower.substringAfterLast('.', "")
                            val stem = lower.substringBeforeLast('.')
                            val modCount = StormWorldGameItem.extractModCount(lower)
                            val dlcCount = StormWorldGameItem.extractDlcCount(lower)
                            val hasRus = lower.contains("rus") || lower.contains("рус")
                            val tidMatch = Regex("""\b(01[0-9a-f]{14})\b""").find(lower) ?: Regex("""\[([0-9a-f]{16})\]""").find(lower)
                            val rawTid = tidMatch?.groupValues?.get(1)?.lowercase(Locale.ROOT) ?: ""
                            val num = rawTid.toULongOrNull(16) ?: 0uL
                            var baseTid = if (num != 0uL) (num and 0xFFFFFFFFFFFFE000uL).toString(16).padStart(16, '0').lowercase(Locale.ROOT) else ""
                            val (resolvedDispVer, resolvedIntVer) = org.yuzu.yuzu_emu.utils.GameHelper.resolveVersionFromNames(listOf(lower), extractVer(lower), extractInternalVer(lower))
                            var fileVer = resolvedDispVer
                            var fileIntVer = resolvedIntVer
                            var fileTid = rawTid
                            var fileAddonCount = 0

                            val cleanTitleStr = stem.replace(Regex("""[\\/:*?"<>|]"""), " ").trim()
                            val matchingGm = installedGames.firstOrNull { gm ->
                                val gmName = try { File(Uri.decode(gm.path)).name } catch (_: Exception) { "" }
                                gmName.equals(lower, ignoreCase = true) || (cleanTitleStr.length >= 4 && gm.title.contains(cleanTitleStr, ignoreCase = true))
                            }
                            if (matchingGm != null) {
                                if (fileTid.isEmpty()) fileTid = matchingGm.programIdHex.trim().lowercase(Locale.ROOT)
                                if (baseTid.isEmpty()) {
                                    val n = fileTid.toULongOrNull(16) ?: 0uL
                                    if (n != 0uL) baseTid = (n and 0xFFFFFFFFFFFFE000uL).toString(16).padStart(16, '0').lowercase(Locale.ROOT)
                                }
                                if (fileVer.isEmpty() || fileVer == "1.0.0") fileVer = matchingGm.version.trim().lowercase(Locale.ROOT).removePrefix("v").trim()
                                if (fileIntVer.isEmpty()) fileIntVer = matchingGm.internalVersion.trim().removePrefix("v").trim()
                                fileAddonCount = matchingGm.addonCount
                            } else if ((baseTid.isEmpty() || fileVer.isEmpty()) && f.canRead()) {
                                try {
                                    if (fileTid.isEmpty()) {
                                        fileTid = org.yuzu.yuzu_emu.utils.GameMetadata.getProgramId(f.absolutePath).trim().lowercase(Locale.ROOT)
                                        val n = fileTid.toULongOrNull(16) ?: 0uL
                                        if (n != 0uL) baseTid = (n and 0xFFFFFFFFFFFFE000uL).toString(16).padStart(16, '0').lowercase(Locale.ROOT)
                                    }
                                    if (fileVer.isEmpty() || fileVer == "1.0.0") {
                                        val mVer = org.yuzu.yuzu_emu.utils.GameMetadata.getVersion(f.absolutePath, false).trim().lowercase(Locale.ROOT).removePrefix("v").trim()
                                        if (mVer.isNotEmpty()) fileVer = mVer
                                    }
                                    if (fileIntVer.isEmpty()) {
                                        val mIntVer = org.yuzu.yuzu_emu.utils.GameMetadata.getInternalVersion(f.absolutePath).trim().removePrefix("v").trim()
                                        if (mIntVer.isNotEmpty() && mIntVer != "0") fileIntVer = mIntVer
                                    }
                                    fileAddonCount = org.yuzu.yuzu_emu.utils.GameMetadata.getAddonCount(f.absolutePath)
                                } catch (_: Throwable) {}
                            }

                            val parsed = LocalGameFile(
                                name = lower,
                                stem = stem,
                                extension = ext,
                                tid = fileTid,
                                baseTid = baseTid,
                                version = fileVer,
                                internalVersion = fileIntVer,
                                modCount = modCount,
                                dlcCount = dlcCount,
                                hasRus = hasRus,
                                cleanTitle = cleanTitleStr,
                                addonCount = fileAddonCount
                            )
                            cachedParsedFiles[cacheKey] = parsed
                            allFiles.add(parsed)
                            recordInstalledFormat(fileTid, baseTid, matchingGm?.title ?: cleanTitleStr, cleanTitleStr, ext)
                        }
                    }
                }
            }

            for (dir in gameDirs) {
                try {
                    val uri = Uri.parse(dir.uriString)
                    if (uri.scheme == "content") {
                        val rootDoc = DocumentFile.fromTreeUri(ctx, uri)
                        scanDoc(rootDoc, 0)
                    } else {
                        val path = uri.path ?: dir.uriString
                        scanFile(File(path), 0)
                    }
                } catch (_: Exception) {}
            }

            return InstalledLibraryIndex(allFiles, installedFormatsByTitleId, installedFormatsByTitle)
        }

        fun prewarmInstalledLibraryIndex(context: Context): InstalledLibraryIndex {
            val existing = cachedInstalledLibraryIndex
            if (existing != null && existing.allFiles.isNotEmpty()) {
                return existing
            }
            val disk = loadDiskInstalledLibraryIndex(context)
            if (disk != null && disk.allFiles.isNotEmpty()) {
                cachedInstalledLibraryIndex = disk
                kotlinx.coroutines.CoroutineScope(Dispatchers.IO).launch {
                    try {
                        val fresh = buildInstalledLibraryIndex(context)
                        cachedInstalledLibraryIndex = fresh
                        saveDiskInstalledLibraryIndex(context, fresh)
                    } catch (_: Throwable) {}
                }
                return disk
            }
            val fresh = buildInstalledLibraryIndex(context)
            cachedInstalledLibraryIndex = fresh
            saveDiskInstalledLibraryIndex(context, fresh)
            return fresh
        }

        fun applyDownloadedStatus(
            games: List<StormWorldGameItem>,
            index: InstalledLibraryIndex,
            installedGamesList: List<org.yuzu.yuzu_emu.model.Game> = emptyList()
        ) {
            val allFiles = index.allFiles
            val installedFormatsByTitleId = index.installedFormatsByTitleId
            val installedFormatsByTitle = index.installedFormatsByTitle

            games.forEach { g ->
                val expectedExt = g.extensionClean.lowercase(Locale.ROOT)
                val tid = g.serialId.trim().lowercase(Locale.ROOT)
                val tidNum = tid.toULongOrNull(16) ?: 0uL
                val baseTid = if (tidNum != 0uL) (tidNum and 0xFFFFFFFFFFFFE000uL).toString(16).padStart(16, '0').lowercase(Locale.ROOT) else ""
                val cleanTitle = g.title.replace(Regex("""[\\/:*?"<>|]"""), "_").trim().lowercase(Locale.ROOT)
                val cleanFinal = (if (g.finalTitle.isNotEmpty()) g.finalTitle else g.title).replace(Regex("""[\\/:*?"<>|]"""), "_").trim().lowercase(Locale.ROOT)
                val normTitle = g.title.replace(Regex("""[\\/:*?"<>|]"""), " ").trim().lowercase(Locale.ROOT)
                val normFinal = (if (g.finalTitle.isNotEmpty()) g.finalTitle else g.title).replace(Regex("""[\\/:*?"<>|]"""), " ").trim().lowercase(Locale.ROOT)

                val rawVer = g.version.trim().lowercase(Locale.ROOT).removePrefix("v").trim()
                val rawIntVer = g.internalVersion.trim().lowercase(Locale.ROOT).removePrefix("v").trim()
                val (resolvedVer, resolvedIntVer) = org.yuzu.yuzu_emu.utils.GameHelper.resolveVersionFromNames(listOf(g.finalTitle, g.title), rawVer, rawIntVer)

                val fullTitle = "${g.finalTitle} ${g.title}".lowercase(Locale.ROOT)
                val gameIsRus = fullTitle.contains("rus") || fullTitle.contains("рус")
                val gameModCount = maxOf(g.modCount, StormWorldGameItem.extractModCount(fullTitle))
                val gameDlcCount = maxOf(g.dlcCount, StormWorldGameItem.extractDlcCount(fullTitle))
                val gameIsMod = gameModCount > 0
                val gameHasDlc = gameDlcCount > 0

                val entryFormat = (g.realExtension.ifEmpty { g.extensionClean })
                    .removePrefix(".")
                    .trim()
                    .lowercase(Locale.ROOT)

                val formatsForTid = if (tid.isNotEmpty() && tid != "0" && tid != "-" && tid != "-") installedFormatsByTitleId[tid] else null
                val formatsForBaseTid = if (baseTid.isNotEmpty()) installedFormatsByTitleId[baseTid] else null
                val formatsForTitle = if (normTitle.isNotEmpty()) installedFormatsByTitle[normTitle] else null
                val formatsForFinal = if (normFinal.isNotEmpty()) installedFormatsByTitle[normFinal] else null
                val hasExactFormatInstalled = if (entryFormat.isNotEmpty()) {
                    (formatsForTid?.contains(entryFormat) == true) ||
                    (formatsForBaseTid?.contains(entryFormat) == true) ||
                    (formatsForTitle?.contains(entryFormat) == true) ||
                    (formatsForFinal?.contains(entryFormat) == true)
                } else {
                    true
                }

                val installedInModel = installedGamesList.any { ig ->
                    val igUri = Uri.parse(ig.path)
                    val igExt = (FileUtil.getExtension(igUri).ifEmpty { ig.extension }).lowercase(Locale.ROOT).removePrefix(".")
                    if (entryFormat.isNotEmpty() && igExt.isNotEmpty() && igExt != entryFormat) {
                        return@any false
                    }
                    val igPid = ig.programIdHex.lowercase(Locale.ROOT)
                    val igTitleNorm = ig.title.replace(Regex("""[\/:*?"<>|]"""), " ").trim().lowercase(Locale.ROOT)
                    (tid.isNotEmpty() && tid != "0" && tid != "-" && tid != "-" && igPid == tid) ||
                    (baseTid.isNotEmpty() && igPid.startsWith(baseTid.take(13))) ||
                    (cleanTitle.length >= 4 && (igTitleNorm == normTitle || igTitleNorm.contains(normTitle) || normTitle.contains(igTitleNorm)))
                }

                g.isDownloaded = hasExactFormatInstalled && (installedInModel || allFiles.any { cand ->
                    if (entryFormat.isNotEmpty() && cand.extension.isNotEmpty() && cand.extension != entryFormat) {
                        return@any false
                    }
                    val idMatch = (tid.isNotEmpty() && tid != "-" && tid != "-" && (cand.tid == tid || cand.name.contains(tid))) ||
                                  (baseTid.isNotEmpty() && (cand.baseTid == baseTid || (cand.tid.isNotEmpty() && cand.tid.startsWith(baseTid.take(13))))) ||
                                  (cleanFinal.isNotEmpty() && (cand.stem == cleanFinal || cand.name.contains(cleanFinal))) ||
                                  (normFinal.isNotEmpty() && (cand.cleanTitle == normFinal || cand.cleanTitle.contains(normFinal))) ||
                                  (cleanTitle.isNotEmpty() && cleanTitle.length >= 4 && (cand.stem == cleanTitle || cand.name.contains(cleanTitle)))

                    if (!idMatch) {
                        return@any false
                    }

                    if (gameIsMod != (cand.modCount > 0)) {
                        return@any false
                    }
                    if (gameIsMod && gameModCount > 0 && cand.modCount > 0 && cand.modCount < gameModCount) {
                        return@any false
                    }

                    if (cand.dlcCount > 0) {
                        if (cand.dlcCount != gameDlcCount) {
                            return@any false
                        }
                    } else if (gameHasDlc) {
                        val dlcCoveredByNand = (cand.addonCount >= gameDlcCount)
                        val isLooseNonCatalogFilename = !cand.name.contains("(1g")
                        if (!dlcCoveredByNand && !isLooseNonCatalogFilename) {
                            return@any false
                        }
                    }

                    if (gameIsMod && gameIsRus != cand.hasRus) {
                        return@any false
                    }

                    val hasSpecificVer = resolvedVer.isNotEmpty() && resolvedVer != "1.0.0" && resolvedVer != "-" && resolvedVer != "-"
                    val hasSpecificIntVer = resolvedIntVer.isNotEmpty() && resolvedIntVer != "0"
                    if (hasSpecificVer || hasSpecificIntVer) {
                        var verMatched = false
                        if (cand.version.isNotEmpty() && (cand.version == resolvedVer || cand.version == resolvedIntVer)) {
                            verMatched = true
                        }
                        if (hasSpecificIntVer && cand.internalVersion.isNotEmpty() && cand.internalVersion == resolvedIntVer) {
                            verMatched = true
                        }
                        if (cand.name.contains(resolvedVer) || cand.name.contains("v$resolvedVer")) {
                            verMatched = true
                        }
                        if (hasSpecificIntVer && (cand.name.contains(resolvedIntVer) || cand.name.contains("v$resolvedIntVer"))) {
                            verMatched = true
                        }
                        if (cand.version.isEmpty() || (cand.version == "1.0.0" && !cand.name.contains("(1g"))) {
                            verMatched = true
                        }
                        if (!verMatched) {
                            return@any false
                        }
                    } else if (resolvedVer == "1.0.0" || resolvedIntVer == "0") {
                        if (cand.version.isNotEmpty() && cand.version != "1.0.0" && cand.version != "0" && cand.name.contains("(1g")) {
                            return@any false
                        }
                    }

                    true
                })
            }
        }

        val dynamicCoverCache = java.util.concurrent.ConcurrentHashMap<String, String>()

        val EMOJI_CLEAN_REGEX = Regex("""[\uD83C-\uDBFF\uDC00-\uDFFF\u2600-\u27BF\u2300-\u23FF\u2B50-\u2B55\u203C-\u2049\u25AA-\u25FE\uFE00-\uFE0F]""")

        @JvmStatic
        fun cleanEmoji(text: String): String = text.replace(EMOJI_CLEAN_REGEX, "").trim()

        @JvmStatic
        fun formatSizeBytes(bytes: Long, context: Context? = null): String {
            val ctx = context ?: try { org.yuzu.yuzu_emu.YuzuApplication.appContext } catch (_: Exception) { null }
            val isRu = try {
                val loc = ctx?.resources?.configuration?.locales?.get(0) ?: Locale.getDefault()
                loc.language.equals("ru", ignoreCase = true)
            } catch (_: Exception) {
                Locale.getDefault().language.equals("ru", ignoreCase = true)
            }

            val uB = if (isRu) "Б" else "B"
            val uKb = if (isRu) "КБ" else "KB"
            val uMb = if (isRu) "МБ" else "MB"
            val uGb = if (isRu) "ГБ" else "GB"

            val locale = if (isRu) Locale("ru", "RU") else Locale.US

            return when {
                bytes <= 0L -> "0 $uB"
                bytes < 1024L -> "$bytes $uB"
                bytes < 1024L * 1024L -> {
                    val kb = bytes / 1024.0
                    String.format(locale, "%.1f %s", kb, uKb)
                }
                bytes < 1024L * 1024L * 1024L -> {
                    val mb = bytes / (1024.0 * 1024.0)
                    String.format(locale, "%.2f %s", mb, uMb)
                }
                else -> {
                    val gb = bytes / (1024.0 * 1024.0 * 1024.0)
                    String.format(locale, "%.2f %s", gb, uGb)
                }
            }
        }

        @JvmStatic
        fun parseSizeToBytes(sizeStr: String): Long {
            val trimmed = sizeStr.trim().uppercase(Locale.ROOT)
            val num = trimmed.replace(",", ".").replace(Regex("[^0-9.]"), "").toDoubleOrNull() ?: 0.0
            return when {
                trimmed.endsWith("ГБ") || trimmed.endsWith("GB") -> (num * 1024.0 * 1024.0 * 1024.0).toLong()
                trimmed.endsWith("МБ") || trimmed.endsWith("MB") -> (num * 1024.0 * 1024.0).toLong()
                trimmed.endsWith("КБ") || trimmed.endsWith("KB") -> (num * 1024.0).toLong()
                else -> num.toLong()
            }
        }

        @JvmStatic
        fun localizeSizeString(sizeStr: String): String {
            if (sizeStr.isBlank() || sizeStr == "-" || sizeStr == "-") return sizeStr
            val bytes = parseSizeToBytes(sizeStr)
            return if (bytes > 0L) {
                formatSizeBytes(bytes)
            } else {
                val ctx = try { org.yuzu.yuzu_emu.YuzuApplication.appContext } catch (_: Exception) { null }
                val isRu = try {
                    val loc = ctx?.resources?.configuration?.locales?.get(0) ?: Locale.getDefault()
                    loc.language.equals("ru", ignoreCase = true)
                } catch (_: Exception) {
                    Locale.getDefault().language.equals("ru", ignoreCase = true)
                }
                val gb = if (isRu) "ГБ" else "GB"
                val mb = if (isRu) "МБ" else "MB"
                val kb = if (isRu) "КБ" else "KB"
                val b = if (isRu) "Б" else "B"
                val s = sizeStr
                    .replace(Regex("(?i)\\b(?:GB|ГБ)\\b"), gb)
                    .replace(Regex("(?i)\\b(?:MB|МБ)\\b"), mb)
                    .replace(Regex("(?i)\\b(?:KB|КБ)\\b"), kb)
                    .replace(Regex("(?i)\\b(?:B|Б)\\b"), b)
                if (isRu) s.replace(".", ",") else s.replace(",", ".")
            }
        }

        data class CloudFormatVariant(
            val extension: String,
            val size: String,
            val fileSizeBytes: Long
        )

        val KNOWN_CLOUD_FORMAT_VARIANTS: Map<String, List<CloudFormatVariant>> = emptyMap()

        val SWITCH_CDN_ICONS = mapOf(
            "01007F600B134000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_AssassinsCreedIIIDefinitiveEdition_image500w.jpg",
            "01009B90006DC000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_SuperMarioMaker2_image500w.jpg",
            "0100F3E024DFC000" to "https://assets.nintendo.eu/image/private/f_auto,q_auto,w_500/pnikpcs0uhydw9lw8672",
            "0100FD8022DAA000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/supermariogalaxy2/1x1_NSwitch_SuperMarioGalaxy2_image500w.jpg",
            "058E630A38C70000" to "https://upload.wikimedia.org/wikipedia/en/d/d9/HellfireCoverSmall.jpg",
            "0100C69018E4A000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/1x1_NSwitchDS_TheLastFaith_image500w.jpg",
            "0100CEA007D08000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/SQ_NSwitchDS_CryptOfTheNecroDancerNintendoSwitchEdition_image500w.jpg",
            "0100B36008F90000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/inazumaelevenvictoryroad/1x1_InazumaElevenVictoryRoad_EN_image500w.jpg",
            "0100CA400E300000" to "https://img-eshop.cdn.nintendo.net/i/77cf808ec79894dca98a64d9c0b281f3b513992f84897967f8e115891d4cd91f.jpg",
            "0100000000010000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_SuperMarioOdyssey_Alt01_image500w.jpg",
            "01008CF01BAAC000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/1x1_NSwitch_TheLegendofZeldaEchoesOfWisdom_image500w.jpg",
            "01005EC01E6A4000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/1x1_NSwitchDS_DaveTheDiver_image500w.jpg",
            "01001BB01E8E2000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/fantasianneodimension/1x1_FantasianNeoDimension_image500w.jpg",
            "010042D00D900000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_LegoStarWarsTheSkywalkerSaga_image500w.jpg",
            "01007EF00011E000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/wii_u_20/SQ_WiiU_TheLegendOfZeldaBreathOfTheWild_image500w.jpg",
            "0100E65002BB8000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/SQ_NSwitchDS_StardewValley_image500w.jpg",
            "0100EAE010560000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_CaptainTsubasaRiseOfNewChampions_image500w.jpg",
            "0100152000022000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_MarioKart8Deluxe_image500w.jpg",
            "010013F009B88000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/SQ_NSwitchDS_XenoCrisis_image500w.jpg",
            "010075D026910000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/poppyplaytimechapter5/1x1_PoppyPlaytimeChapter5_image500w.jpg",
            "0100BC0018138000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/1x1_NSwitch_SuperMarioRPG_image500w.jpg",
            "0100F7901971C000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/dungeons4nintendoswitchedition/1x1_Dungeons4NintendoSwitchEdition_image500w.jpg",
            "01009D6022DC2000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/reus2/1x1_Reus2_image500w.jpg",
            "019232F2781D0000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/virtual_console_nintendo_3ds_8/SQ_3DSVC_DrMario_image500w.jpg",
            "01008E20257E0000" to "https://assets.nintendo.eu/image/private/f_auto,q_auto,w_500/zcxmw0qbm6ytnvgf69ey",
            "010015100B514000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/1x1_NSwitch_SuperMarioBrosWonder_image500w.jpg",
            "0100F8F00C4F2000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_DCSuperHeroGirlsTeenPower_image500w.jpg",
            "010093801237C000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_MetroidDread_image500w.jpg",
            "0100F2200C984000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_MortalKombat11_image500w.jpg",
            "0100C2801F22C000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/talesofberseriaremastered/1x1_TalesOfBerseriaRemastered_image500w.jpg",
            "01006560184E6000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/1x1_NSwitch_MortalKombat1_image500w.jpg",
            "010034B00E14C000" to "https://upload.wikimedia.org/wikipedia/en/8/80/Tokyo_2020_game_cover.png",
            "010092A0172E4000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/1x1_NSwitch_ItTakesTwo_image500w.jpg",
            "010022201229A000" to "https://img-eshop.cdn.nintendo.net/i/2035f3f0fc956dc61d691a2d3234974d6416f8175a9fc0989bfb8e6cf9477c92.jpg",
            "01002FC00412C000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_LittleNightmaresCompleteEdition_image500w.jpg",
            "0100BDA01AABC000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/riftofthenecrodancer/1x1_RiftOfTheNecroDancer_image500w.jpg",
            "0100ECD018EBE000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/1x1_NSwitch_PaperMarioTheThousandYearDoor_GB_en_image500w.jpg",
            "0100FA501AF90000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/1x1_NSwitchDS_CastlevaniaDominusCollection_image500w.jpg",
            "010033100691A000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/SQ_NSwitchDS_TheComaRecut_image500w.jpg",
            "01849C8CA8080000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_9/SQ_N64_MarioKart64_image500w.jpg",
            "0100FF100FB68000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_FindingTeddyTwoDefinitiveEdition_image500w.jpg",
            "01001AA022B66000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/tentacletango/1x1_TentacleTango_image500w.jpg",
            "0100A31020078000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/thecoma2bcatacomb/1x1_TheComa2BCatacomb_image500w.jpg",
            "0100F43008C44000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/pokemonlegendsza/1x1_NSwitch2_PokemonLegendsZA_KV_GB_en_image500w.jpg",
            "010003000E146000" to "https://upload.wikimedia.org/wikipedia/en/1/1a/Mario_%26_Sonic_at_the_Olympic_Games_Tokyo_2020_box_art.jpg",
            "0100C3801C786000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/1x1_NSwitchDS_PoppyPlaytimeChapter1_image500w.jpg",
            "010019401051C000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/1x1_NSwitch_MarioStrikersBattleLeagueFootball_image500w.jpg",
            "010033001F050000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/ysvstrailsintheskyalternativesaga/1x1_YsVsTrailsInTheSkyAlternativeSaga_image500w.jpg",
            "0100BDE00862A000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_MarioTennisAces_image500w.jpg",
            "01006C900CC60000" to "https://img-eshop.cdn.nintendo.net/i/fc9a60cfb3a86cc0fbb45cc5377cd3d4ae1fa5dd05ebd8be991480992c809d46.jpg",
            "010028600EBDA000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_SuperMario3DWorldAndBowsersFury_image500w.jpg",
            "01000B900D8B0000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/SQ_NSwitchDS_CadenceOfHyruleCryptOfTheNecroDancerFeaturingTheLegendOfZelda_v2_image500w.jpg",
            "01006DD02868A000" to "https://assets.nintendo.eu/image/private/f_auto,q_auto,w_500/mv8kxcjjajbjx536qx0q",
            "0100FC001ACE0000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/anvilsaga/1x1_AnvilSaga_image500w.jpg",
            "01008F1008DA6000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/SQ_NSwitchDS_DarkestDungeon_image500w.jpg",
            "010020D01AD24000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/1x1_NSwitchDS_AnimalWell_V3_image500w.jpg",
            "010059D020C26000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/marvelcosmicinvasion_1/1x1_MarvelCosmicInvasion_image500w.jpg",
            "01007A2027548000" to "https://assets.nintendo.eu/image/private/f_auto,q_auto,w_500/fg0htmfgjrnu87m4m9oo",
            "0100E1C0252F8000" to "https://assets.nintendo.eu/image/private/f_auto,q_auto,w_500/fj3inknfvf8hvgfjerci",
            "0100EC9010258000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/SQ_NSwitchDS_StreetsOfRage4_image500w.jpg",
            "010040502453E000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/vampirecrawlerstheturbowildcardfromvampiresurvivors/1x1_VampireCrawlersTheTurboWildcardFromVampireSurvivors_image500w.jpg",
            "0100BB901FA12000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/littlebigadventuretwinsensquest/1x1_LittleBigAdventureTwinsensQuest_image500w.jpg",
            "01007DE013A48000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/SQ_NSwitchDS_GoldenForce_image500w.jpg",
            "01052BA7AC450000" to "https://www.nintendo.com/eu/media/images/03_teaser_module_1_square/games_3/wiiu_download_software_1/TM_WiiUDS_DuckTalesRemastered_image500w.png",
            "01542031DCEC0000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/virtual_console_nintendo_3ds_8/SQ_3DSVC_SuperMarioBros_image500w.jpg",
            "01006BB00C6F0000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_TheLegendOfZeldaLinksAwakening_image500w.jpg",
            "0100217023F6C000" to "https://assets.nintendo.eu/image/private/f_auto,q_auto,w_500/wk30tmoq2t6mvfhlo4ee",
            "0100317013770000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_MarioAndRabbidsSparksOfHope_enGB_image500w.jpg",
            "010036B0034E4000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_SuperMarioParty_image500w.jpg",
            "0100D3801E6CE000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/poppyplaytimechapter2/1x1_PoppyPlaytimeChapter2_image500w.jpg",
            "01001B300B9BE000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_DiabloIIIEternalCollection_image500w.jpg",
            "010026800E304000" to "https://img-eshop.cdn.nintendo.net/i/7a48b73ce4dbcacbf25a4103ffad0f4414bcefc0a39d94ebcdc28f66e2e09f7d.jpg",
            "010099C022B96000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/supermariogalaxy/1x1_NSwitch_SuperMarioGalaxy_image500w.jpg",
            "0100BAC01E57E000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/1x1_NSwitchDS_YsXNordics_image500w.jpg",
            "010094D023A28000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/drillcore/1x1_DrillCore_image500w.jpg",
            "0100B7C01169C000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/SQ_NSwitchDS_TheComa2ViciousSisters_image500w.jpg",
            "0100307018934000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/1x1_NSwitch_Signalis_image500w.jpg",
            "01009720213B0000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/captaintsubasa2worldfighters/1x1_CaptainTsubasa2WorldFighters_image500w.jpg",
            "01005CF01E784000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/1x1_NSwitchDS_TeenageMutantNinjaTurtlesSplinteredFate_new_image500w.jpg",
            "01006D0017F7A000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/1x1_NSwitch_MarioLuigiBrothership_Base_GB_en_image500w.jpg",
            "010063301BD50000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/superrobotwarsy/1x1_SuperRobotWarsY_image500w.jpg",
            "0132B3143DF50000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/virtual_console_nintendo_3ds_8/SQ_3DSVC_SuperMarioBros_image500w.jpg",
            "01002C0008E52000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_TalesOfVesperiaDefinitiveEdition_image500w.jpg",
            "0100A3900C3E2000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_PaperMarioTheOrigamiKing_image500w.jpg",
            "0100FBE015910000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/1x1_NSwitch_TheLegendOfHeroesTrailsToAzure_image500w.jpg",
            "0100C6A0235D4000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/deviljam/1x1_DevilJam_image500w.jpg",
            "0100EA80032EA000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_NewSuperMarioBrosUDeluxe_image500w.jpg",
            "0100A4601ECA8000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/1x1_NSwitchDS_CryptCustodian_image500w.jpg",
            "01005E701D168000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/talesofgracesfremastered/1x1_TalesOfGracesFRemastered_image500w.jpg",
            "010044700DEB0000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_AssassinsCreedTheRebelCollection_image500w.jpg",
            "010066101A55A000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/littlenightmaresiii_1/1x1_LittleNightmaresIII_image500w.jpg",
            "01008BA02525A000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_2_games/dispatchns2e/1x1_DispatchNS2E_image500w.jpg",
            "9B485EB8" to "https://upload.wikimedia.org/wikipedia/en/a/a5/Grand_Theft_Auto_V.png",
            "0100852026502000" to "https://assets.nintendo.eu/image/private/f_auto,q_auto,w_500/pgsmphppjax0yb5aydgk",
            "010097100EDD6000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_LittleNightmaresII_image500w.jpg",
            "0100622020F5A000" to "https://assets.nintendo.eu/image/private/f_auto,q_auto,w_500/ufxlo3aficvsyiamjzg7",
            "0100E5E01C098000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/1x1_NSwitch_DarkestDungeonII_image500w.jpg",
            "01006FE013472000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_MarioPartySuperStars_image500w.jpg",
            "010057901E9E6000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/underlinguprising/1x1_UnderlingUprising_image500w.jpg",
            "0100304027592000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/urbanjungle/1x1_UrbanJungle_image500w.jpg",
            "0100B11027658000" to "https://assets.nintendo.eu/image/private/f_auto,q_auto,w_500/xnznx3wpdmxfyrjxwfq6",
            "0100965017338000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/1x1_NSwitch_SuperMarioPartyJamboree_BASE_image500w.jpg",
            "0100646009FBE000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_DeadCells_image500w.jpg",
            "01009A5009A9E000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_ShiningResonanceRefrain_image500w.jpg",
            "010040F01EC60000" to "https://assets.nintendo.eu/image/private/f_auto,q_auto,w_500/uuov0vj1qffnjd27os5d",
            "0100726014352000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/SQ_NSwitchDS_DiabloIIResurrected_image500w.jpg",
            "010067300059A000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_MarioAndRabbidsKingdomBattle_EU_image500w.jpg",
            "0100D59022590000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/scottpilgrimex/1x1_ScottPilgrimEx_image500w.jpg",
            "010004D00A9C0000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/SQ_NSwitchDS_Aggelos_image500w.jpg",
            "01002DA013484000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_TheLegendOfZeldaSkywardSwordHD_image500w.jpg",
            "0100BD601EC3E000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/poppyplaytimechapter3/1x1_PoppyPlaytimeChapter3_image500w.jpg",
            "010089A0197E4000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/1x1_NSwitchDS_VampireSurvivors_image500w.jpg",
            "01002EF01A316000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/1x1_NSwitchDS_Brotato_image500w.jpg",
            "010058C017024000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/1x1_NSwitch_Dungeon3NintendoSwitchEdition_image500w.jpg",
            "0100A2902051A000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/poppyplaytimechapter4/1x1_PoppyPlaytimeChapter4_image500w.jpg",
            "0100670014482000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/SQ_NSwitchDS_AssassinsCreedTheEzioCollection_image500w.jpg",
            "0100AC300919A000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/SQ_NSwitchDS_Firewatch_image500w.jpg",
            "0100F1101BB9E000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/talesofxilliaremastered/1x1_TalesOfXilliaRemastered_image500w.jpg",
            "0100919027DBE000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/thecoma3bloodlines/1x1_TheComa3Bloodlines_image500w.jpg",
            "0100B51020B68000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/terminator2dnofate/1x1_Terminator2DNoFate_image500w.jpg",
            "010097F018538000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_download_software/1x1_NSwitchDS_DaveTheDiver_image500w.jpg",
            "01001B90277BE000" to "https://assets.nintendo.eu/image/private/f_auto,q_auto,w_500/sm89rnvoxaacheso2a9b",
            "0100EB60202C8000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/kalanoro/1x1_Kalanoro_image500w.jpg",
            "01008970149B0000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/1x1_NSwitch_RabbidsPartyOfLegends_EN_image500w.jpg",
            "0100A410169A4000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/1x1_NSwitch_TalesOfSymphoniaRemastered_image500w.jpg",
            "0100F2C0115B6000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/1x1_NSwitch_TloZTearsOfTheKingdom_BASE_image500w.jpg",
            "010027901C89C000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/hellokittyislandadventure/1x1_HelloKittyIslandAdventure_image500w.jpg",
            "01000EB0276F2000" to "https://www.nintendo.com/eu/media/images/assets/nintendo_switch_games/garfieldescapefrommonday/1x1_GarfieldEscapeFromMonday_image500w.jpg",
            "0100B99019412000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/1x1_NSwitch_MarioVsDonkeyKong_image500w.jpg",
            "0100C9C00E25C000" to "https://www.nintendo.com/eu/media/images/11_square_images/games_18/nintendo_switch_5/SQ_NSwitch_MarioGolfSuperRush_image500w.jpg",
        )

        val sharedHttpClient: OkHttpClient by lazy {
            OkHttpClient.Builder()
                .dispatcher(Dispatcher().apply {
                    maxRequests = 32
                    maxRequestsPerHost = 16
                })
                .connectionPool(ConnectionPool(16, 5, TimeUnit.MINUTES))
                .connectTimeout(15, TimeUnit.SECONDS)
                .readTimeout(30, TimeUnit.SECONDS)
                .writeTimeout(30, TimeUnit.SECONDS)
                .retryOnConnectionFailure(true)
                .build()
        }

        fun newInstance(): StormGamesWorldDialogFragment {
            return StormGamesWorldDialogFragment()
        }

        @Volatile
        private var memoryCachedCatalog: List<StormWorldGameItem>? = null
        @Volatile
        private var catalogIndexBySerial: Map<String, StormWorldGameItem>? = null
        @Volatile
        private var isWarmingCatalog = false

        fun compareVersions(v1: String, v2: String): Int {
            val clean1 = v1.trim().removePrefix("v").removePrefix("V").split(" ").firstOrNull().orEmpty()
            val clean2 = v2.trim().removePrefix("v").removePrefix("V").split(" ").firstOrNull().orEmpty()
            val p1 = clean1.split(".").mapNotNull { it.takeWhile { c -> c.isDigit() }.toIntOrNull() }
            val p2 = clean2.split(".").mapNotNull { it.takeWhile { c -> c.isDigit() }.toIntOrNull() }
            for (idx in 0 until maxOf(p1.size, p2.size)) {
                val n1 = p1.getOrElse(idx) { 0 }
                val n2 = p2.getOrElse(idx) { 0 }
                if (n1 > n2) return 1
                if (n1 < n2) return -1
            }
            return 0
        }

        private fun buildCatalogSerialIndex(list: List<StormWorldGameItem>): Map<String, StormWorldGameItem> {
            val map = HashMap<String, StormWorldGameItem>(list.size * 2)
            fun putPreferred(key: String, item: StormWorldGameItem) {
                if (key.isEmpty()) return
                val existing = map[key]
                if (existing == null) {
                    map[key] = item
                    return
                }
                val cmp = compareVersions(item.version, existing.version)
                val takeNew = cmp > 0 || (cmp == 0 && (item.modCount > existing.modCount || item.dlcCount > existing.dlcCount))
                val mergedDlc = maxOf(existing.dlcCount, item.dlcCount)
                val mergedMod = maxOf(existing.modCount, item.modCount)
                val chosen = if (takeNew) item else existing
                val other = if (takeNew) existing else item
                val mergedLangs = if (chosen.textLangs.any { it.contains("MOD", ignoreCase = true) }) {
                    chosen.textLangs
                } else {
                    (chosen.textLangs + other.textLangs.filter { it.contains("MOD", ignoreCase = true) }).distinct()
                }
                val mergedFinalTitle = if (org.yuzu.yuzu_emu.model.Game.extractModTag(chosen.finalTitle).isNotEmpty()) {
                    chosen.finalTitle
                } else if (org.yuzu.yuzu_emu.model.Game.extractModTag(other.finalTitle).isNotEmpty()) {
                    other.finalTitle
                } else {
                    chosen.finalTitle
                }
                map[key] = chosen.copy(dlcCount = mergedDlc, modCount = mergedMod, textLangs = mergedLangs, finalTitle = mergedFinalTitle)
            }
            for (item in list) {
                val k = item.serialId.trim().removePrefix("0x").removePrefix("0X").uppercase(Locale.ROOT)
                if (k.isNotEmpty() && k != "-") {
                    putPreferred(k, item)
                    val tidVal = k.toULongOrNull(16)
                    if (tidVal != null && tidVal != 0uL) {
                        val baseTid = (tidVal and 0xFFFFFFFFFFFFF7FFuL).toString(16).padStart(16, '0').uppercase(Locale.ROOT)
                        if (baseTid != k) {
                            putPreferred(baseTid, item)
                        }
                    }
                }
            }
            return map
        }

        fun prewarmCatalogCache(context: Context, onReady: (() -> Unit)? = null) {
            if (catalogIndexBySerial != null) {
                onReady?.invoke()
                return
            }
            if (isWarmingCatalog) return
            isWarmingCatalog = true
            kotlinx.coroutines.CoroutineScope(kotlinx.coroutines.Dispatchers.IO).launch {
                try {
                    val list = getCachedCatalog(context.applicationContext)
                    catalogIndexBySerial = buildCatalogSerialIndex(list)
                    if (onReady != null) {
                        kotlinx.coroutines.withContext(kotlinx.coroutines.Dispatchers.Main) {
                            onReady()
                        }
                    }
                } catch (_: Throwable) {
                } finally {
                    isWarmingCatalog = false
                }
            }
        }

        fun getCachedCatalogItem(context: Context, serialIdHex: String): StormWorldGameItem? {
            val key = serialIdHex.trim().removePrefix("0x").removePrefix("0X").uppercase(Locale.ROOT)
            if (key.isEmpty()) return null
            var index = catalogIndexBySerial
            if (index == null) {
                prewarmCatalogCache(context)
                return null
            }
            index[key]?.let { return it }
            val tidVal = key.toULongOrNull(16)
            if (tidVal != null && tidVal != 0uL) {
                val baseTid = (tidVal and 0xFFFFFFFFFFFFF7FFuL).toString(16).padStart(16, '0').uppercase(Locale.ROOT)
                index[baseTid]?.let { return it }
            }
            return null
        }

        fun getCachedCatalog(context: Context): List<StormWorldGameItem> {
            memoryCachedCatalog?.let { return it }
            return try {
                // Baseline bundled assets catalog
                val assetList = mutableListOf<StormWorldGameItem>()
                try {
                    val assetJson = context.assets.open(CATALOG_CACHE_FILE).bufferedReader().use { it.readText() }
                    if (assetJson.isNotBlank()) {
                        val arr = JSONArray(assetJson)
                        for (i in 0 until arr.length()) {
                            val obj = arr.optJSONObject(i) ?: continue
                            assetList.add(StormWorldGameItem.fromJson(obj))
                        }
                    }
                } catch (_: Exception) {}

                val file = File(context.filesDir, CATALOG_CACHE_FILE)
                // Preserve catalog cache across app updates so update badges appear immediately

                val jsonStr = if (file.exists() && file.length() > 0) {
                    file.readText()
                } else {
                    ""
                }

                val list = mutableListOf<StormWorldGameItem>()
                if (jsonStr.isNotBlank()) {
                    val jsonArr = JSONArray(jsonStr)
                    for (i in 0 until jsonArr.length()) {
                        val obj = jsonArr.optJSONObject(i) ?: continue
                        val item = StormWorldGameItem.fromJson(obj)
                        val resolvedCover = if (item.cover.isNotBlank() && item.cover.startsWith("http")) {
                            item.cover
                        } else {
                            SWITCH_CDN_ICONS[item.serialId.uppercase(Locale.ROOT)] ?: item.cover
                        }
                        list.add(item.copy(cover = resolvedCover))
                    }
                }

                // Merge items from bundled assets that may be missing in filesDir cache
                val presentKeys = list.map { "${it.id}|${it.realExtension.lowercase(Locale.ROOT)}" }.toSet()
                for (ai in assetList) {
                    val key = "${ai.id}|${ai.realExtension.lowercase(Locale.ROOT)}"
                    if (key !in presentKeys) {
                        val resolvedCover = if (ai.cover.isNotBlank() && ai.cover.startsWith("http")) {
                            ai.cover
                        } else {
                            SWITCH_CDN_ICONS[ai.serialId.uppercase(Locale.ROOT)] ?: ai.cover
                        }
                        list.add(ai.copy(cover = resolvedCover))
                    }
                }

                if (list.isEmpty()) {
                    for (ai in assetList) {
                        val resolvedCover = if (ai.cover.isNotBlank() && ai.cover.startsWith("http")) {
                            ai.cover
                        } else {
                            SWITCH_CDN_ICONS[ai.serialId.uppercase(Locale.ROOT)] ?: ai.cover
                        }
                        list.add(ai.copy(cover = resolvedCover))
                    }
                }

                // Ensure all KNOWN_CLOUD_FORMAT_VARIANTS are injected if missing
                for ((tid, variants) in KNOWN_CLOUD_FORMAT_VARIANTS) {
                    val baseItem = list.firstOrNull { it.serialId.equals(tid, ignoreCase = true) } ?: continue
                    for (v in variants) {
                        val isNsz = v.extension.equals(".nsz", ignoreCase = true)
                        val targetId = if (isNsz && variants.size > 1) 10000000 + baseItem.rawGameId else baseItem.rawGameId
                        val targetKey = "${targetId}|${v.extension.lowercase(Locale.ROOT)}"
                        val alreadyExists = list.any { "${it.id}|${it.realExtension.lowercase(Locale.ROOT)}" == targetKey }
                        if (!alreadyExists) {
                            val resolvedCover = if (baseItem.cover.isNotBlank() && baseItem.cover.startsWith("http")) {
                                baseItem.cover
                            } else {
                                SWITCH_CDN_ICONS[tid] ?: baseItem.cover
                            }
                            list.add(
                                baseItem.copy(
                                    id = targetId,
                                    realExtension = v.extension,
                                    size = v.size,
                                    fileSizeBytes = v.fileSizeBytes,
                                    cover = resolvedCover
                                )
                            )
                        }
                    }
                }

                val result = list.filterNot { item ->
                    val t = "${item.finalTitle} ${item.title} ${item.version}".lowercase(Locale.ROOT)
                    t.contains("копия") || t.contains("рљропрёсџ") || t.contains("(copy)")
                }.distinctBy { item ->
                    val k = (item.serialId.ifEmpty { item.title }).uppercase(Locale.ROOT)
                    val cleanVer = item.version.split(" ").firstOrNull().orEmpty()
                    val langs = item.textLangs.sorted().joinToString(",")
                    val ext = item.extensionClean
                    val rawId = item.rawGameId
                    "$k|$cleanVer|${item.internalVersion}|$langs|${item.dlcCount}|${item.modCount}|$ext|$rawId"
                }
                memoryCachedCatalog = result
                catalogIndexBySerial = buildCatalogSerialIndex(result)
                result
            } catch (e: Exception) {
                Log.error("[StormGamesWorld] Failed to read cached catalog: ${e.message}")
                emptyList()
            }
        }

        fun saveCatalogCache(context: Context, games: List<StormWorldGameItem>) {
            memoryCachedCatalog = games
            catalogIndexBySerial = buildCatalogSerialIndex(games)
            try {
                val jsonArr = JSONArray()
                for (g in games) {
                    jsonArr.put(g.toJson())
                }
                val file = File(context.filesDir, CATALOG_CACHE_FILE)
                file.writeText(jsonArr.toString())
            } catch (e: Exception) {
                Log.error("[StormGamesWorld] Failed to save cached catalog: ${e.message}")
            }
        }

        private val syncFlightLock = Any()
        private val catalogSyncScope = kotlinx.coroutines.CoroutineScope(kotlinx.coroutines.SupervisorJob() + Dispatchers.IO)
        @Volatile
        private var activeSyncDeferred: kotlinx.coroutines.Deferred<List<StormWorldGameItem>>? = null

        suspend fun syncCatalogInBackground(context: Context, forceRefresh: Boolean = false): List<StormWorldGameItem> {
            val appCtx = context.applicationContext ?: context
            if (forceRefresh) {
                memoryCachedCatalog = null
                catalogIndexBySerial = null
                runCatching { File(appCtx.filesDir, CATALOG_CACHE_FILE).delete() }
            }
            val deferred = synchronized(syncFlightLock) {
                val current = if (forceRefresh) null else activeSyncDeferred
                if (current != null && current.isActive) {
                    current
                } else {
                    val created = catalogSyncScope.async {
                        try {
                            syncCatalogInternal(appCtx, forceRefresh)
                        } finally {
                            synchronized(syncFlightLock) {
                                activeSyncDeferred = null
                            }
                        }
                    }
                    activeSyncDeferred = created
                    created
                }
            }
            return deferred.await()
        }

        private suspend fun syncCatalogInternal(context: Context, forceRefresh: Boolean = false): List<StormWorldGameItem> = withContext(Dispatchers.IO) {
            // Prewarm installed library index in background so opening SGW is 0 ms instant
            try {
                prewarmInstalledLibraryIndex(context)
            } catch (_: Throwable) {}

            try {
                val ts = System.currentTimeMillis()
                val formatsMap = HashMap<Int, JSONArray>()
                try {
                    val fmtReq = Request.Builder()
                        .url("https://stormgamesworld.ru/uploads/switch-catalog-formats.json?t=$ts")
                        .header("User-Agent", "STORM_SWITCH/18.7.0 (Android)")
                        .header("Cache-Control", "no-cache")
                        .build()
                    val fmtResp = sharedHttpClient.newCall(fmtReq).execute()
                    val fmtBody = if (fmtResp.isSuccessful) fmtResp.body?.string().orEmpty() else ""
                    fmtResp.close()
                    if (fmtBody.startsWith("{")) {
                        val fmtRoot = JSONObject(fmtBody)
                        val keys = fmtRoot.keys()
                        while (keys.hasNext()) {
                            val k = keys.next()
                            val gid = k.toIntOrNull() ?: continue
                            val arr = fmtRoot.optJSONArray(k) ?: continue
                            if (arr.length() > 0) formatsMap[gid] = arr
                        }
                    }
                } catch (_: Exception) {}

                val req = Request.Builder()
                    .url("https://stormgamesworld.ru/api/games/index?refresh=1&t=$ts")
                    .header("User-Agent", "STORM_SWITCH/18.7.0 (Android)")
                    .header("Cache-Control", "no-cache")
                    .build()

                val resp = sharedHttpClient.newCall(req).execute()
                val body = resp.body?.string().orEmpty()
                resp.close()

                val jsonArray = JSONArray(body)

                // Dynamically probe newly added Switch 1 games that are not yet listed in static
                // switch-catalog-formats.json via bounded parallel HEAD /api/games/{id}/download
                // requests so new games/MOD variants appear automatically while 404 ghosts stay hidden.
                if (formatsMap.isNotEmpty()) {
                    val probeCacheFile = File(context.filesDir, "storm_world_probe_cache.json")
                    val probeCache = try {
                        if (probeCacheFile.exists()) JSONObject(probeCacheFile.readText()) else JSONObject()
                    } catch (_: Exception) {
                        JSONObject()
                    }
                    val okTtlMs = 24L * 3600L * 1000L
                    val errTtlMs = 6L * 3600L * 1000L
                    val toProbe = mutableListOf<Triple<Int, String, String>>()
                    val excludedIds = setOf(1305, 1306, 1342, 1343, 1344, 1345, 1349)

                    fun makeVariantArray(fmtIn: String, fileName: String, sizeBytes: Long, sizeFallback: String): JSONArray {
                        val fmt = fmtIn.ifEmpty { "nsz" }.lowercase(Locale.ROOT)
                        val vObj = JSONObject().apply {
                            put("format", fmt)
                            put("extension", ".$fmt")
                            if (fileName.isNotEmpty()) put("fileName", fileName)
                            if (sizeBytes > 0L) put("sizeBytes", sizeBytes)
                            if (sizeFallback.isNotEmpty()) put("size", sizeFallback)
                        }
                        return JSONArray().put(vObj)
                    }

                    for (i in 0 until jsonArray.length()) {
                        val obj = jsonArray.optJSONObject(i) ?: continue
                        if (obj.optString("platformName") != "Nintendo Switch") continue
                        if (obj.optString("platformTypeName") != "CONSOLES") continue
                        if (!obj.optBoolean("fileExists", false) || !obj.optBoolean("hasFile", false)) continue
                        val sz = localizeSizeString(obj.optString("size", "").trim())
                        if (sz.isEmpty() || sz == "-") continue
                        val gid = obj.optInt("id")
                        if (gid <= 0 || gid in excludedIds) continue
                        val existingVariants = obj.optJSONArray("variants")
                        if ((existingVariants != null && existingVariants.length() > 0) || formatsMap.containsKey(gid)) continue

                        val titleMeta = obj.optString("finalTitle")
                        val key = gid.toString()
                        val cached = if (!forceRefresh) probeCache.optJSONObject(key) else null
                        if (cached != null &&
                            cached.optString("title") == titleMeta &&
                            cached.optString("size") == sz
                        ) {
                            val st = cached.optInt("status", 0)
                            val cachedTs = cached.optLong("ts", 0L)
                            if (st == 200 && (ts - cachedTs) < okTtlMs) {
                                formatsMap[gid] = makeVariantArray(
                                    cached.optString("format", "nsz"),
                                    cached.optString("fileName", ""),
                                    cached.optLong("sizeBytes", 0L),
                                    sz
                                )
                                continue
                            } else if (st == 404 && (ts - cachedTs) < errTtlMs) {
                                continue
                            }
                        }
                        toProbe.add(Triple(gid, titleMeta, sz))
                    }

                    if (toProbe.isNotEmpty()) {
                        var probeDirty = false
                        val utf8Re = Regex("""filename\*\s*=\s*UTF-8''([^;]+)""", RegexOption.IGNORE_CASE)
                        val plainRe = Regex("""filename\s*=\s*"?([^";]+)"?""", RegexOption.IGNORE_CASE)
                        for (chunk in toProbe.chunked(8)) {
                            val results = coroutineScope {
                                chunk.map { (gid, titleMeta, sz) ->
                                    async(Dispatchers.IO) {
                                        try {
                                            val headReq = Request.Builder()
                                                .url("https://stormgamesworld.ru/api/games/$gid/download")
                                                .head()
                                                .header("User-Agent", "STORM_SWITCH/18.7.0 (Android)")
                                                .header("Cache-Control", "no-cache")
                                                .build()
                                            sharedHttpClient.newCall(headReq).execute().use { headResp ->
                                                val code = headResp.code
                                                if (code == 200) {
                                                    val disp = headResp.header("Content-Disposition").orEmpty()
                                                    val fileName = utf8Re.find(disp)?.groupValues?.get(1)?.trim()?.let {
                                                        try { java.net.URLDecoder.decode(it, "UTF-8") } catch (_: Exception) { it }
                                                    } ?: plainRe.find(disp)?.groupValues?.get(1)?.trim().orEmpty()
                                                    var fmt = headResp.header("X-Format").orEmpty().trim().removePrefix(".").lowercase(Locale.ROOT)
                                                    if (fmt.isEmpty() && fileName.contains('.')) {
                                                        val extCand = fileName.substringAfterLast('.').lowercase(Locale.ROOT)
                                                        if (extCand == "nsz" || extCand == "nsp" || extCand == "xci" || extCand == "xcz") {
                                                            fmt = extCand
                                                        }
                                                    }
                                                    if (fmt.isEmpty()) fmt = "nsz"
                                                    val sizeBytes = headResp.header("Content-Length")?.trim()?.toLongOrNull() ?: 0L
                                                    Triple(gid, 200, Triple(fmt, fileName, sizeBytes))
                                                } else if (code == 404 || code == 410) {
                                                    Triple(gid, 404, Triple("", "", 0L))
                                                } else {
                                                    null
                                                }
                                            }
                                        } catch (_: Exception) {
                                            null
                                        }
                                    }
                                }.awaitAll()
                            }
                            for (idxRes in results.indices) {
                                val res = results[idxRes] ?: continue
                                val (gid, code, meta) = res
                                val (_, titleMeta, sz) = chunk[idxRes]
                                if (code == 200) {
                                    val (fmt, fileName, sizeBytes) = meta
                                    formatsMap[gid] = makeVariantArray(fmt, fileName, sizeBytes, sz)
                                    probeCache.put(gid.toString(), JSONObject().apply {
                                        put("status", 200)
                                        put("title", titleMeta)
                                        put("size", sz)
                                        put("format", fmt)
                                        put("fileName", fileName)
                                        put("sizeBytes", sizeBytes)
                                        put("ts", ts)
                                    })
                                    probeDirty = true
                                } else if (code == 404) {
                                    probeCache.put(gid.toString(), JSONObject().apply {
                                        put("status", 404)
                                        put("title", titleMeta)
                                        put("size", sz)
                                        put("ts", ts)
                                    })
                                    probeDirty = true
                                }
                            }
                        }
                        if (probeDirty) {
                            try {
                                probeCacheFile.writeText(probeCache.toString())
                            } catch (_: Exception) {}
                        }
                    }
                }
                val candidateList = mutableListOf<StormWorldGameItem>()
                val cachedGames = if (forceRefresh) emptyList() else try {
                    getCachedCatalog(context)
                } catch (_: Exception) {
                    emptyList()
                }
                val cachedById = cachedGames.groupBy { it.rawGameId }

                for (i in 0 until jsonArray.length()) {
                    val obj = jsonArray.optJSONObject(i) ?: continue
                    val platform = obj.optString("platformName")
                    val platformType = obj.optString("platformTypeName")
                    val fileExists = obj.optBoolean("fileExists", false)
                    val hasFile = obj.optBoolean("hasFile", false)
                    val sizeStr = localizeSizeString(obj.optString("size", "").trim())

                    val isSw1 = (platform == "Nintendo Switch")
                    val isSw2 = (platform == "Nintendo Switch 2")
                    val gameIdCheck = obj.optInt("id")
                    val fmtVariants = formatsMap[gameIdCheck]
                    val hasFmtVariant = fmtVariants != null && fmtVariants.length() > 0 && fmtVariants.optJSONObject(0)?.optLong("sizeBytes", 0L) ?: 0L > 0L
                    val effectiveFileExists = fileExists || hasFmtVariant
                    val effectiveHasFile = hasFile || hasFmtVariant
                    val effectiveSizeStr = if (sizeStr.isNotEmpty() && sizeStr != "-") sizeStr else {
                        localizeSizeString(fmtVariants?.optJSONObject(0)?.optString("size", "").orEmpty().trim())
                    }
                    if ((isSw1 || isSw2) && platformType == "CONSOLES" && effectiveFileExists && effectiveHasFile && effectiveSizeStr.isNotEmpty() && effectiveSizeStr != "-") {
                        val regList = mutableListOf<String>()
                        val regArr = obj.optJSONArray("regions")
                        if (regArr != null) {
                            for (r in 0 until regArr.length()) regList.add(regArr.optString(r))
                        }

                        val langList = mutableListOf<String>()
                        val langArr = obj.optJSONArray("textLangs")
                        if (langArr != null) {
                            for (l in 0 until langArr.length()) langList.add(langArr.optString(l))
                        }

                        val rawTitle = obj.optString("title")
                        val rawFinalTitle = obj.optString("finalTitle")
                        var rawVersion = obj.optString("version", "1.0.0").removePrefix("v").removePrefix("V").trim()
                        var internalVer = ""
                        var serialId = obj.optString("serialId").trim()

                        val versionRegex = Regex("""\(\s*([^-\)]+?)\s*-\s*(\d+)\s*-\s*([0-9A-Fa-f]{16})\s*\)""")
                        val match = versionRegex.find(rawFinalTitle) ?: versionRegex.find(rawTitle)
                        if (match != null) {
                            val vStr = match.groupValues[1].removePrefix("v").removePrefix("V").trim()
                            if (vStr.isNotEmpty()) rawVersion = vStr
                            internalVer = match.groupValues[2].trim()
                            if (serialId.isEmpty()) serialId = match.groupValues[3].trim()
                        }

                        val dlcMatch = Regex("""(?:\+|[\(\[])(\d+)D(?:\)|\]|\+)""", RegexOption.IGNORE_CASE).find(rawFinalTitle)
                        val dlcNum = dlcMatch?.groupValues?.get(1)?.toIntOrNull() ?: 0

                        val modMatch = Regex("""(?:\+|[\(\[])(\d+)M(?:\)|\]|\+)""", RegexOption.IGNORE_CASE).find(rawFinalTitle)
                        var modNum = modMatch?.groupValues?.get(1)?.toIntOrNull() ?: 0
                        if (modNum == 0) {
                            if (rawFinalTitle.contains("MOD", ignoreCase = true) || rawTitle.contains("MOD", ignoreCase = true) ||
                                langList.any { it.contains("MOD", ignoreCase = true) || it.contains("русификатор", ignoreCase = true) || it.contains("озвучка", ignoreCase = true) } ||
                                rawFinalTitle.contains("русификатор", ignoreCase = true) || rawTitle.contains("русификатор", ignoreCase = true) ||
                                rawFinalTitle.contains("озвучка", ignoreCase = true) || rawTitle.contains("озвучка", ignoreCase = true)) {
                                modNum = 1
                            }
                        }

                        val gameId = obj.optInt("id")
                        if (gameId == 1305 || gameId == 1306 || gameId == 1342 || gameId == 1343 ||
                            gameId == 1344 || gameId == 1345 || gameId == 1349) {
                            continue
                        }
                        val cleanSerial = serialId.uppercase(Locale.ROOT)
                        val serverVariants = obj.optJSONArray("variants") ?: formatsMap[gameId]
                        if (!isSw2 && formatsMap.isNotEmpty() && (serverVariants == null || serverVariants.length() == 0) && !formatsMap.containsKey(gameId)) {
                            continue
                        }
                        val serverFormat = obj.optString("format", "").trim().removePrefix(".").lowercase(Locale.ROOT)
                        val serverExtField = obj.optString("extension", "").trim().removePrefix(".").lowercase(Locale.ROOT)
                        val resolvedServerFmt = serverFormat.ifEmpty { serverExtField }
                        val knownVariants = KNOWN_CLOUD_FORMAT_VARIANTS[cleanSerial]

                        if (serverVariants != null && serverVariants.length() > 0) {
                            val vCount = serverVariants.length()
                            for (vi in 0 until vCount) {
                                val vObj = serverVariants.optJSONObject(vi) ?: continue
                                val vFmt = vObj.optString("format", "").trim().removePrefix(".").lowercase(Locale.ROOT)
                                if (vFmt.isEmpty()) continue
                                val vExt = ".$vFmt"
                                val vBytes = vObj.optLong("sizeBytes", 0L)
                                val vSize = localizeSizeString(vObj.optString("size", "").ifEmpty { effectiveSizeStr })
                                val isNsz = vFmt == "nsz"
                                val effectiveId = if (isNsz && vCount > 1) 10000000 + gameId else gameId
                                candidateList.add(
                                    StormWorldGameItem(
                                        id = effectiveId,
                                        title = rawTitle,
                                        finalTitle = rawFinalTitle,
                                        version = if (rawVersion.isNotEmpty()) rawVersion else "1.0.0",
                                        internalVersion = internalVer,
                                        serialId = serialId,
                                        size = vSize,
                                        fileSizeBytes = vBytes,
                                        cover = obj.optString("cover").ifEmpty {
                                            SWITCH_CDN_ICONS[cleanSerial] ?: ""
                                        },
                                        fileExists = effectiveFileExists,
                                        hasFile = effectiveHasFile,
                                        regions = regList,
                                        textLangs = langList,
                                        realExtension = vExt,
                                        extensionVerified = true,
                                        dlcCount = dlcNum,
                                        modCount = modNum,
                                        platformName = platform
                                    )
                                )
                            }
                        } else if (knownVariants != null && knownVariants.isNotEmpty()) {
                            // Known multiple formats or format override
                            for (v in knownVariants) {
                                val isNsz = v.extension.equals(".nsz", ignoreCase = true)
                                val effectiveId = if (isNsz && knownVariants.size > 1) 10000000 + gameId else gameId
                                candidateList.add(
                                    StormWorldGameItem(
                                        id = effectiveId,
                                        title = rawTitle,
                                        finalTitle = rawFinalTitle,
                                        version = if (rawVersion.isNotEmpty()) rawVersion else "1.0.0",
                                        internalVersion = internalVer,
                                        serialId = serialId,
                                        size = v.size,
                                        fileSizeBytes = v.fileSizeBytes,
                                        cover = obj.optString("cover").ifEmpty {
                                            SWITCH_CDN_ICONS[cleanSerial] ?: ""
                                        },
                                        fileExists = effectiveFileExists,
                                        hasFile = effectiveHasFile,
                                        regions = regList,
                                        textLangs = langList,
                                        realExtension = v.extension,
                                        dlcCount = dlcNum,
                                        modCount = modNum,
                                        platformName = platform
                                    )
                                )
                            }
                        } else {
                            val cachedVariants = if (forceRefresh || resolvedServerFmt.isNotEmpty()) emptyList() else cachedById[gameId].orEmpty().filter { it.extensionVerified }
                            if (cachedVariants.size > 1) {
                                for (cv in cachedVariants) {
                                    val isNsz = cv.realExtension.equals(".nsz", ignoreCase = true)
                                    val effectiveId = if (isNsz && cv.id >= 10000000) cv.id else if (isNsz) 10000000 + gameId else gameId
                                    candidateList.add(
                                        StormWorldGameItem(
                                            id = effectiveId,
                                            title = rawTitle,
                                            finalTitle = rawFinalTitle,
                                            version = if (rawVersion.isNotEmpty()) rawVersion else "1.0.0",
                                            internalVersion = internalVer,
                                            serialId = serialId,
                                            size = cv.size.ifEmpty { effectiveSizeStr },
                                            fileSizeBytes = cv.fileSizeBytes,
                                            cover = obj.optString("cover").ifEmpty {
                                                SWITCH_CDN_ICONS[cleanSerial] ?: ""
                                            },
                                            fileExists = effectiveFileExists,
                                            hasFile = effectiveHasFile,
                                            regions = regList,
                                            textLangs = langList,
                                            realExtension = cv.realExtension,
                                            extensionVerified = true,
                                            dlcCount = dlcNum,
                                            modCount = modNum
                                        )
                                    )
                                }
                            } else {
                                val fullTitleLower = "$rawFinalTitle $rawTitle".lowercase(Locale.ROOT)
                                val detectedExt = when {
                                    resolvedServerFmt.isNotEmpty() -> ".$resolvedServerFmt"
                                    fullTitleLower.contains(".nsz") || fullTitleLower.contains("[nsz]") || fullTitleLower.contains("(nsz)") -> ".nsz"
                                    fullTitleLower.contains(".xcz") || fullTitleLower.contains("[xcz]") || fullTitleLower.contains("(xcz)") -> ".xcz"
                                    fullTitleLower.contains(".xci") || fullTitleLower.contains("[xci]") || fullTitleLower.contains("(xci)") -> ".xci"
                                    fullTitleLower.contains(".nsp") || fullTitleLower.contains("[nsp]") || fullTitleLower.contains("(nsp)") -> ".nsp"
                                    cachedVariants.isNotEmpty() && cachedVariants[0].realExtension.isNotEmpty() -> cachedVariants[0].realExtension
                                    else -> ".nsp"
                                }
                                val isVerified = resolvedServerFmt.isNotEmpty() || cachedVariants.isNotEmpty()

                                candidateList.add(
                                    StormWorldGameItem(
                                        id = gameId,
                                        title = rawTitle,
                                        finalTitle = rawFinalTitle,
                                        version = if (rawVersion.isNotEmpty()) rawVersion else "1.0.0",
                                        internalVersion = internalVer,
                                        serialId = serialId,
                                        size = effectiveSizeStr,
                                        cover = obj.optString("cover").ifEmpty {
                                            SWITCH_CDN_ICONS[cleanSerial] ?: ""
                                        },
                                        fileExists = effectiveFileExists,
                                        hasFile = effectiveHasFile,
                                        regions = regList,
                                        textLangs = langList,
                                        realExtension = detectedExt,
                                        extensionVerified = isVerified,
                                        dlcCount = dlcNum,
                                        modCount = modNum,
                                        platformName = platform
                                    )
                                )
                            }
                        }
                    }
                }

                val verifiedGames = candidateList
                    .filterNot { item ->
                        val t = "${item.finalTitle} ${item.title} ${item.version}".lowercase(Locale.ROOT)
                        t.contains("копия") || t.contains("рљропрёсџ") || t.contains("(copy)")
                    }
                    .distinctBy { item ->
                        val k = (item.serialId.ifEmpty { item.title }).uppercase(Locale.ROOT)
                        val cleanVer = item.version.split(" ").firstOrNull().orEmpty()
                        val langs = item.textLangs.sorted().joinToString(",")
                        val ext = item.extensionClean
                        val rawId = item.rawGameId
                        "$k|$cleanVer|${item.internalVersion}|$langs|${item.dlcCount}|${item.modCount}|$ext|$rawId"
                    }

                fun compareVers(v1: String, v2: String): Int {
                    val p1 = v1.removePrefix("v").removePrefix("V").split(".").mapNotNull { it.toIntOrNull() }
                    val p2 = v2.removePrefix("v").removePrefix("V").split(".").mapNotNull { it.toIntOrNull() }
                    for (idx in 0 until maxOf(p1.size, p2.size)) {
                        val n1 = p1.getOrElse(idx) { 0 }
                        val n2 = p2.getOrElse(idx) { 0 }
                        if (n1 > n2) return 1
                        if (n1 < n2) return -1
                    }
                    return 0
                }

                fun calcPriority(g: StormWorldGameItem): Int {
                    val t = "${g.finalTitle} ${g.title}".uppercase(Locale.ROOT)
                    if (t.contains("MOD - RUS") || t.contains("MOD - M. RUS") ||
                        t.contains("MOD-RUS") || t.contains("MOD - M.RUS")) {
                        return 300
                    }
                    if (t.contains("[RUS]") || t.contains("(RUS)") ||
                        t.contains(" RUS ") || t.endsWith(" RUS")) {
                        return 200
                    }
                    for (l in g.textLangs) {
                        val lu = l.uppercase(Locale.ROOT)
                        if (lu == "RUS" || lu.contains("RUSSIAN") || lu.contains("РУССКИЙ")) {
                            return 200
                        }
                    }
                    return 100
                }

                val groups = mutableMapOf<String, MutableList<StormWorldGameItem>>()
                for (g in verifiedGames) {
                    val key = g.serialId.ifEmpty { g.finalTitle.ifEmpty { g.title } }.uppercase(Locale.ROOT)
                    groups.getOrPut(key) { mutableListOf() }.add(g)
                }

                for ((_, list) in groups) {
                    if (list.size <= 1) {
                        for (g in list) g.isRecommended = false
                        continue
                    }

                    // If all items only differ by extension/format (same version, dlc, mod), don't show recommended star
                    val distinctVersions = list.map { "${it.version}|${it.dlcCount}|${it.modCount}" }.distinct()
                    if (distinctVersions.size <= 1) {
                        for (g in list) g.isRecommended = false
                        continue
                    }

                    var best: StormWorldGameItem? = null
                    for (g in list) {
                        g.isRecommended = false
                        if (best == null) {
                            best = g
                            continue
                        }
                        val prioCur = calcPriority(g)
                        val prioBest = calcPriority(best)
                        if (prioCur > prioBest) {
                            best = g
                        } else if (prioCur == prioBest) {
                            val cmp = compareVers(g.version, best.version)
                            if (cmp > 0 || (cmp == 0 && g.id > best.id)) {
                                best = g
                            }
                        }
                    }
                    best?.isRecommended = true
                }

                val sortedGames = verifiedGames.sortedWith { a, b ->
                    val keyA = a.serialId.ifEmpty { a.finalTitle.ifEmpty { a.title } }.uppercase(Locale.ROOT)
                    val keyB = b.serialId.ifEmpty { b.finalTitle.ifEmpty { b.title } }.uppercase(Locale.ROOT)
                    val keyCmp = keyA.compareTo(keyB)
                    if (keyCmp != 0) {
                        keyCmp
                    } else {
                        if (a.isRecommended != b.isRecommended) {
                            if (a.isRecommended) -1 else 1
                        } else {
                            val prioA = calcPriority(a)
                            val prioB = calcPriority(b)
                            if (prioA != prioB) {
                                prioB.compareTo(prioA)
                            } else {
                                val verCmp = compareVers(b.version, a.version)
                                if (verCmp != 0) verCmp else {
                                    val extCmp = a.extensionClean.compareTo(b.extensionClean)
                                    if (extCmp != 0) extCmp else a.id.compareTo(b.id)
                                }
                            }
                        }
                    }
                }

                if (sortedGames.isNotEmpty()) {
                    saveCatalogCache(context, sortedGames)
                }
                sortedGames
            } catch (e: kotlinx.coroutines.CancellationException) {
                throw e
            } catch (e: Exception) {
                Log.warning("[StormGamesWorld] Sync fallback to cache (${e.message})")
                getCachedCatalog(context)
            }
        }
    }
}
