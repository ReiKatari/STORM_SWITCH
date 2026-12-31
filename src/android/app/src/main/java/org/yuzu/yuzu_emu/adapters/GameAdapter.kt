// SPDX-FileCopyrightText: Copyright 2025 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.adapters

import android.content.DialogInterface
import android.text.Html
import android.view.LayoutInflater
import android.view.ViewGroup
import android.widget.ImageView
import android.widget.Toast
import androidx.appcompat.app.AppCompatActivity
import androidx.core.content.pm.ShortcutInfoCompat
import androidx.core.content.pm.ShortcutManagerCompat
import androidx.documentfile.provider.DocumentFile
import androidx.lifecycle.ViewModelProvider
import androidx.lifecycle.lifecycleScope
import androidx.navigation.findNavController
import androidx.preference.PreferenceManager
import androidx.viewbinding.ViewBinding
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import org.yuzu.yuzu_emu.HomeNavigationDirections
import org.yuzu.yuzu_emu.R
import org.yuzu.yuzu_emu.YuzuApplication
import org.yuzu.yuzu_emu.databinding.CardGameListBinding
import org.yuzu.yuzu_emu.databinding.CardGameGridBinding
import org.yuzu.yuzu_emu.databinding.CardGameCarouselBinding
import org.yuzu.yuzu_emu.model.Game
import org.yuzu.yuzu_emu.model.GamesViewModel
import org.yuzu.yuzu_emu.utils.GameIconUtils
import org.yuzu.yuzu_emu.utils.GpuDriverHelper
import org.yuzu.yuzu_emu.utils.Log
import org.yuzu.yuzu_emu.utils.ViewUtils.marquee
import org.yuzu.yuzu_emu.viewholder.AbstractViewHolder
import android.os.Build
import androidx.core.net.toUri
import androidx.core.content.edit
import com.google.android.material.dialog.MaterialAlertDialogBuilder
import org.yuzu.yuzu_emu.utils.EdenMaterialDialog
import org.yuzu.yuzu_emu.NativeLibrary
import org.yuzu.yuzu_emu.databinding.CardGameGridCompactBinding
import org.yuzu.yuzu_emu.features.settings.model.BooleanSetting
import org.yuzu.yuzu_emu.features.settings.model.Settings
import org.yuzu.yuzu_emu.fragments.GameFixDialogFragment
import org.yuzu.yuzu_emu.model.GameFixDatabase

class GameAdapter(private val activity: AppCompatActivity) :
    AbstractDiffAdapter<Game, GameAdapter.GameViewHolder>(exact = false) {

    init {
        // Pre-warm the catalog cache asynchronously on Dispatchers.IO
        // to prevent synchronous disk JSON reads during onBindViewHolder scroll
        org.yuzu.yuzu_emu.fragments.StormGamesWorldDialogFragment.prewarmCatalogCache(activity) {
            notifyDataSetChanged()
        }
    }

    companion object {
        const val VIEW_TYPE_GRID = 0
        const val VIEW_TYPE_GRID_COMPACT = 1
        const val VIEW_TYPE_LIST = 2
        const val VIEW_TYPE_CAROUSEL = 3
        private val TITLE_WS_REGEX = Regex("[\\t\\n\\r]+")
    }

    private var viewType = 0

    fun setViewType(type: Int) {
        viewType = type
        notifyDataSetChanged()
    }

    public var cardSize: Int = 0
        private set

    fun setCardSize(size: Int) {
        if (cardSize != size && size > 0) {
            cardSize = size
            notifyDataSetChanged()
        }
    }

    override fun getItemViewType(position: Int): Int = viewType

    override fun onBindViewHolder(holder: GameViewHolder, position: Int) {
        super.onBindViewHolder(holder, position)
        when (getItemViewType(position)) {
            VIEW_TYPE_LIST -> {
                val listBinding = holder.binding as CardGameListBinding
                listBinding.cardGameList.scaleX = 1f
                listBinding.cardGameList.scaleY = 1f
                listBinding.cardGameList.alpha = 1f
                // Reset layout params to XML defaults
                listBinding.root.layoutParams.width = ViewGroup.LayoutParams.MATCH_PARENT
                listBinding.root.layoutParams.height = ViewGroup.LayoutParams.WRAP_CONTENT
            }

            VIEW_TYPE_GRID -> {
                val gridBinding = holder.binding as CardGameGridBinding
                gridBinding.cardGameGrid.scaleX = 1f
                gridBinding.cardGameGrid.scaleY = 1f
                gridBinding.cardGameGrid.alpha = 1f
                // Reset layout params to XML defaults
                gridBinding.root.layoutParams.width = ViewGroup.LayoutParams.MATCH_PARENT
                gridBinding.root.layoutParams.height = ViewGroup.LayoutParams.WRAP_CONTENT
            }

            VIEW_TYPE_GRID_COMPACT -> {
                val gridCompactBinding = holder.binding as CardGameGridCompactBinding
                gridCompactBinding.cardGameGridCompact.scaleX = 1f
                gridCompactBinding.cardGameGridCompact.scaleY = 1f
                gridCompactBinding.cardGameGridCompact.alpha = 1f
                // Reset layout params to XML defaults (same as normal grid)
                gridCompactBinding.root.layoutParams.width = ViewGroup.LayoutParams.MATCH_PARENT
                gridCompactBinding.root.layoutParams.height = ViewGroup.LayoutParams.WRAP_CONTENT
            }

            VIEW_TYPE_CAROUSEL -> {
                val carouselBinding = holder.binding as CardGameCarouselBinding
                // soothens transient flickering
                carouselBinding.cardGameCarousel.scaleY = 0f
                carouselBinding.cardGameCarousel.alpha = 0f
            }
        }
        org.yuzu.yuzu_emu.utils.StormDesignEngine.applyToViewTree(holder.itemView, activity)
    }

    override fun onCreateViewHolder(parent: ViewGroup, viewType: Int): GameViewHolder {
        val binding = when (viewType) {
            VIEW_TYPE_LIST -> CardGameListBinding.inflate(
                LayoutInflater.from(parent.context),
                parent,
                false
            )

            VIEW_TYPE_GRID -> CardGameGridBinding.inflate(
                LayoutInflater.from(parent.context),
                parent,
                false
            )

            VIEW_TYPE_GRID_COMPACT -> CardGameGridCompactBinding.inflate(
                LayoutInflater.from(parent.context),
                parent,
                false
            )

            VIEW_TYPE_CAROUSEL -> CardGameCarouselBinding.inflate(
                LayoutInflater.from(parent.context),
                parent,
                false
            )

            else -> throw IllegalArgumentException("Invalid view type")
        }
        return GameViewHolder(binding, viewType)
    }

    inner class GameViewHolder(
        internal val binding: ViewBinding,
        private val viewType: Int
    ) : AbstractViewHolder<Game>(binding) {

        override fun bind(model: Game) {
            when (viewType) {
                VIEW_TYPE_LIST -> bindListView(model)
                VIEW_TYPE_GRID -> bindGridView(model)
                VIEW_TYPE_CAROUSEL -> bindCarouselView(model)
                VIEW_TYPE_GRID_COMPACT -> bindGridCompactView(model)
            }
        }

        private fun formatVersion(model: Game): String {
            val v = model.version.trim().removePrefix("v").removePrefix("V")
            return if (v.isNotEmpty()) v else "1.0.0"
        }

        private fun checkUpdateAvailable(model: Game): Boolean {
            try {
                val catGame = org.yuzu.yuzu_emu.fragments.StormGamesWorldDialogFragment.getCachedCatalogItem(binding.root.context, model.programIdHex)
                if (catGame != null) {
                    val catVerStr = catGame.version.removePrefix("v").removePrefix("V").trim()
                    if (catVerStr.isEmpty() || catVerStr == "0") {
                        return false
                    }
                    val modVerStr = formatVersion(model)
                    val semCmp = org.yuzu.yuzu_emu.fragments.StormGamesWorldDialogFragment.compareVersions(catVerStr, modVerStr)
                    if (semCmp > 0) return true
                    if (semCmp < 0) return false
                    val catIntVer = catGame.internalVersion.trim().toLongOrNull() ?: 0L
                    val modIntVer = model.internalVersion.trim().toLongOrNull() ?: 0L
                    if (catIntVer > 0L && catIntVer > modIntVer) return true
                }
            } catch (e: Exception) {
                Log.warning("[GameAdapter] checkUpdateAvailable failed: ${e.message}")
            }
            return false
        }

        private fun bindPlatformBadge(badge: android.widget.TextView?, model: Game) {
            if (badge == null) return
            badge.visibility = android.view.View.VISIBLE
            if (model.isSwitch2) {
                badge.setText(R.string.platform_nintendo_switch_2)
                badge.setBackgroundResource(R.drawable.badge_platform_switch2)
            } else {
                badge.setText(R.string.platform_nintendo_switch)
                badge.setBackgroundResource(R.drawable.badge_platform_switch1)
            }
            badge.setTextColor(0xFFFFFFFF.toInt())
        }

        private fun bindBadgeMods(badge: android.widget.TextView?, model: Game) {
            if (badge == null) return
            val installedMods = model.modCount
            val localModLabel = model.modLabel.ifBlank { Game.extractModTag(model.path, model.title) }
            var catalogMods = 0
            var catalogModLabel = ""
            try {
                val catGame = org.yuzu.yuzu_emu.fragments.StormGamesWorldDialogFragment.getCachedCatalogItem(binding.root.context, model.programIdHex)
                if (catGame != null) {
                    if (catGame.modCount > 0) {
                        catalogMods = catGame.modCount
                    }
                    catalogModLabel = catGame.textLangs
                        .firstOrNull { it.contains("MOD", ignoreCase = true) }
                        ?.let { Game.extractModTag(it).ifBlank { Game.normalizeDashAscii(it) } }
                        ?: Game.extractModTag(catGame.finalTitle)
                }
            } catch (e: Exception) {
                Log.warning("[GameAdapter] bindBadgeMods failed: ${e.message}")
            }
            when {
                localModLabel.isNotEmpty() -> {
                    badge.visibility = android.view.View.VISIBLE
                    badge.text = localModLabel
                    badge.setBackgroundResource(R.drawable.badge_mod_local)
                    badge.setTextColor(0xFFECFDF5.toInt())
                }
                installedMods > 0 -> {
                    badge.visibility = android.view.View.VISIBLE
                    badge.text = if (catalogModLabel.isNotEmpty()) {
                        catalogModLabel
                    } else {
                        badge.context.getString(R.string.game_badge_mods_count_fmt, installedMods)
                    }
                    badge.setBackgroundResource(R.drawable.badge_mod_local)
                    badge.setTextColor(0xFFECFDF5.toInt())
                }
                catalogModLabel.isNotEmpty() -> {
                    badge.visibility = android.view.View.VISIBLE
                    badge.text = catalogModLabel
                    badge.setBackgroundResource(R.drawable.badge_mod_catalog)
                    badge.setTextColor(0xFFF5F3FF.toInt())
                }
                catalogMods > 0 -> {
                    badge.visibility = android.view.View.VISIBLE
                    badge.text = badge.context.getString(R.string.game_badge_mods_catalog_fmt, catalogMods)
                    badge.setBackgroundResource(R.drawable.badge_mod_catalog)
                    badge.setTextColor(0xFFF5F3FF.toInt())
                }
                else -> {
                    badge.visibility = android.view.View.GONE
                }
            }
        }

        private fun bindVersionBadge(badge: android.widget.TextView?, model: Game) {
            if (badge == null) return
            val ver = formatVersion(model)
            if (checkUpdateAvailable(model)) {
                badge.text = badge.context.getString(R.string.game_badge_update_avail_fmt, ver)
                badge.setTextColor(0xFF00F0FF.toInt())
                badge.setTypeface(null, android.graphics.Typeface.BOLD)
            } else {
                badge.text = ver
                badge.setTextColor(com.google.android.material.color.MaterialColors.getColor(badge, com.google.android.material.R.attr.colorOnSurface))
                badge.setTypeface(null, android.graphics.Typeface.NORMAL)
            }
        }

        private fun bindBadgeInternalVersion(badge: android.widget.TextView?, model: Game) {
            if (badge == null) return
            var iv = model.internalVersion.trim().removePrefix("v").removePrefix("V")
            val num = iv.toLongOrNull() ?: 0L
            if (num in 1..999L) {
                // If it's a raw update number mistakenly stored (like "3" or "13"), multiply by 65536
                iv = (num * 65536L).toString()
                model.internalVersion = iv
            }
            val textToShow = if (iv.isNotEmpty()) iv else "0"
            badge.visibility = android.view.View.VISIBLE
            badge.text = textToShow
        }

        private fun bindBadgeAddons(badge: android.widget.TextView?, model: Game) {
            if (badge == null) return
            var count = model.addonCount
            if (count == 0) {
                try {
                    val catGame = org.yuzu.yuzu_emu.fragments.StormGamesWorldDialogFragment.getCachedCatalogItem(binding.root.context, model.programIdHex)
                    if (catGame != null && catGame.dlcCount > 0) {
                        count = catGame.dlcCount
                    }
                } catch (e: Exception) {
                    Log.warning("[GameAdapter] bindBadgeAddons failed: ${e.message}")
                }
            }
            if (count > 0) {
                badge.visibility = android.view.View.VISIBLE
                badge.text = badge.context.getString(R.string.game_badge_dlc_count_fmt, count)
            } else {
                badge.visibility = android.view.View.GONE
            }
        }

        private fun bindListView(model: Game) {
            val listBinding = binding as CardGameListBinding

            listBinding.imageGameScreen.scaleType = ImageView.ScaleType.CENTER_CROP
            GameIconUtils.loadGameIcon(model, listBinding.imageGameScreen)

            listBinding.badgeGameExtension.text = model.extension
            bindPlatformBadge(listBinding.badgeGamePlatform, model)
            listBinding.textGameTitle.text = model.title.replace(TITLE_WS_REGEX, " ")
            val devText = if (model.developer.isNotEmpty()) {
                "${model.developer} • ${model.programIdHex}"
            } else {
                model.programIdHex
            }
            listBinding.textGameDeveloper.text = devText
            bindVersionBadge(listBinding.badgeGameVersion, model)
            bindBadgeInternalVersion(listBinding.badgeGameInternalVersion, model)
            bindBadgeAddons(listBinding.textGameAddons, model)
            bindBadgeMods(listBinding.badgeGameMods, model)

            listBinding.cardGameList.setOnClickListener { onClick(model) }
            listBinding.cardGameList.setOnLongClickListener { onLongClick(model) }

            // Reset layout params to XML defaults
            listBinding.root.layoutParams.width = ViewGroup.LayoutParams.MATCH_PARENT
            listBinding.root.layoutParams.height = ViewGroup.LayoutParams.WRAP_CONTENT
        }

        private fun bindGridView(model: Game) {
            val gridBinding = binding as CardGameGridBinding

            gridBinding.imageGameScreen.scaleType = ImageView.ScaleType.CENTER_CROP
            GameIconUtils.loadGameIcon(model, gridBinding.imageGameScreen)

            gridBinding.badgeGameExtension.text = model.extension
            bindPlatformBadge(gridBinding.badgeGamePlatform, model)
            gridBinding.textGameTitle.text = model.title.replace(TITLE_WS_REGEX, " ")
            bindVersionBadge(gridBinding.badgeGameVersion, model)
            bindBadgeInternalVersion(gridBinding.badgeGameInternalVersion, model)
            bindBadgeAddons(gridBinding.badgeGameAddons, model)
            bindBadgeMods(gridBinding.badgeGameMods, model)

            gridBinding.cardGameGrid.setOnClickListener { onClick(model) }
            gridBinding.cardGameGrid.setOnLongClickListener { onLongClick(model) }

            // Reset layout params to XML defaults
            gridBinding.root.layoutParams.width = ViewGroup.LayoutParams.MATCH_PARENT
            gridBinding.root.layoutParams.height = ViewGroup.LayoutParams.WRAP_CONTENT
        }

        private fun bindGridCompactView(model: Game) {
            val gridCompactBinding = binding as CardGameGridCompactBinding

            gridCompactBinding.imageGameScreenCompact.scaleType = ImageView.ScaleType.CENTER_CROP
            GameIconUtils.loadGameIcon(model, gridCompactBinding.imageGameScreenCompact)

            gridCompactBinding.badgeGameExtension.text = model.extension
            bindPlatformBadge(gridCompactBinding.badgeGamePlatform, model)
            gridCompactBinding.textGameTitleCompact.text = model.title.replace(TITLE_WS_REGEX, " ")
            bindVersionBadge(gridCompactBinding.badgeGameVersion, model)
            bindBadgeInternalVersion(gridCompactBinding.badgeGameInternalVersion, model)
            bindBadgeAddons(gridCompactBinding.textGameAddonsCompact, model)
            bindBadgeMods(gridCompactBinding.badgeGameMods, model)

            gridCompactBinding.cardGameGridCompact.setOnClickListener { onClick(model) }
            gridCompactBinding.cardGameGridCompact.setOnLongClickListener { onLongClick(model) }

            // Reset layout params to XML defaults (same as normal grid)
            gridCompactBinding.root.layoutParams.width = ViewGroup.LayoutParams.MATCH_PARENT
            gridCompactBinding.root.layoutParams.height = ViewGroup.LayoutParams.WRAP_CONTENT
        }

        private fun bindCarouselView(model: Game) {
            val carouselBinding = binding as CardGameCarouselBinding

            carouselBinding.imageGameScreen.scaleType = ImageView.ScaleType.CENTER_CROP
            GameIconUtils.loadGameIcon(model, carouselBinding.imageGameScreen)

            carouselBinding.badgeGameExtension?.text = model.extension
            bindPlatformBadge(carouselBinding.badgeGamePlatform, model)
            bindVersionBadge(carouselBinding.badgeGameVersion, model)
            bindBadgeInternalVersion(carouselBinding.badgeGameInternalVersion, model)
            bindBadgeAddons(carouselBinding.badgeGameAddons, model)
            bindBadgeMods(carouselBinding.badgeGameMods, model)

            carouselBinding.textGameTitle.text = model.title.replace(TITLE_WS_REGEX, " ")
            carouselBinding.textGameTitle.marquee()
            carouselBinding.cardGameCarousel.setOnClickListener { onClick(model) }
            carouselBinding.cardGameCarousel.setOnLongClickListener { onLongClick(model) }

            carouselBinding.imageGameScreen.contentDescription =
                binding.root.context.getString(R.string.game_image_desc, model.title)

            // Ensure zero-heighted-full-width cards for carousel
            carouselBinding.root.layoutParams.width = cardSize
        }

        fun onClick(game: Game) {
            val gameExists = org.yuzu.yuzu_emu.utils.FileUtil.exists(game.path, suppressLog = true)

            if (!gameExists) {
                Toast.makeText(
                    YuzuApplication.appContext,
                    R.string.loader_error_file_not_found,
                    Toast.LENGTH_LONG
                ).show()

                ViewModelProvider(activity)[GamesViewModel::class.java].reloadGames(true)
                return
            }

            val preferences =
                PreferenceManager.getDefaultSharedPreferences(YuzuApplication.appContext)
            preferences.edit {
                putLong(
                    game.keyLastPlayedTime,
                    System.currentTimeMillis()
                )
            }

            val launch: (Boolean) -> Unit = { useCustom ->
                activity.lifecycleScope.launch {
                    withContext(Dispatchers.IO) {
                        if (NativeLibrary.reloadKeys()) {
                            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.N_MR1) {
                                val shortcut =
                                    ShortcutInfoCompat.Builder(YuzuApplication.appContext, game.path)
                                        .setShortLabel(game.title)
                                        .setIcon(GameIconUtils.getShortcutIcon(activity, game))
                                        .setIntent(game.launchIntent)
                                        .build()
                                ShortcutManagerCompat.pushDynamicShortcut(
                                    YuzuApplication.appContext,
                                    shortcut
                                )
                            }
                        }
                    }
                }

                val action = HomeNavigationDirections.actionGlobalEmulationActivity(game, useCustom)
                try {
                    binding.root.findNavController().navigate(action)
                } catch (e: Exception) {
                    try {
                        androidx.navigation.Navigation.findNavController(activity, R.id.fragment_container).navigate(action)
                    } catch (e2: Exception) {
                        org.yuzu.yuzu_emu.utils.Log.error("[GameAdapter] Failed to navigate to emulation: ${e2.message}")
                    }
                }
            }

            val launchWithAutoFix: (Game) -> Unit = { g ->
                val hadCustom = GameFixDatabase.isUserCustomConfig(g)
                if (hadCustom) {
                    GameFixDatabase.selectedLaunchMode = GameFixDatabase.LaunchMode.AUTO_FIX_WITH_CUSTOM
                    GameFixDatabase.applyFixWithCustomOverrides(g)
                } else {
                    GameFixDatabase.selectedLaunchMode = GameFixDatabase.LaunchMode.AUTO_FIX
                    GameFixDatabase.applyCleanFix(g)
                }
                launch(true)
            }

            val launchWithStandard: (Game) -> Unit = { g ->
                GameFixDatabase.selectedLaunchMode = GameFixDatabase.LaunchMode.GLOBAL
                GameFixDatabase.prepareGlobalLaunch(g)
                launch(false)
            }

            val checkGameFixAndLaunch: () -> Unit = {
                // Stock Vulkan < 1.3 check on Adreno 6xx/7xx with recommendation to use Turnip
                try {
                    if (GpuDriverHelper.isAdrenoGpu() && !GpuDriverHelper.isTurnipDriverActive()) {
                        val vulkanVer = NativeLibrary.getVulkanApiVersion()
                        if (vulkanVer.startsWith("1.1.") || vulkanVer.startsWith("1.0.") || vulkanVer.startsWith("1.2.")) {
                            val warnedKey = "warned_vulkan_legacy_" + vulkanVer
                            val prefs = androidx.preference.PreferenceManager.getDefaultSharedPreferences(activity)
                            if (!prefs.getBoolean(warnedKey, false)) {
                                prefs.edit().putBoolean(warnedKey, true).apply()
                                val gpuModel = try { NativeLibrary.getGpuModel() } catch (e: Exception) { Log.warning("[GameAdapter] getGpuModel failed: ${e.message}"); "Adreno" }
                                android.widget.Toast.makeText(
                                    activity,
                                    activity.getString(R.string.vulkan_legacy_driver_warning, vulkanVer, gpuModel),
                                    android.widget.Toast.LENGTH_LONG
                                ).show()
                            }
                        }
                    }
                } catch (e: Exception) {
                    Log.warning("[GameAdapter] Vulkan legacy check failed: ${e.message}")
                }

                if (GameFixDatabase.isDontAskAgain(activity, game)) {
                    val prefMode = GameFixDatabase.getPreferredLaunchMode(activity, game)
                    when (prefMode) {
                        "standard", "global" -> launchWithStandard(game)
                        "custom" -> {
                            GameFixDatabase.selectedLaunchMode = GameFixDatabase.LaunchMode.CUSTOM
                            GameFixDatabase.prepareCustomLaunch(game)
                            launch(true)
                        }
                        else -> launchWithAutoFix(game)
                    }
                } else {
                    val dialog = GameFixDialogFragment.newInstance(game) { mode ->
                        when (mode) {
                            GameFixDatabase.LaunchMode.GLOBAL -> launch(false)
                            GameFixDatabase.LaunchMode.CANCEL -> { /* User cancelled launch */ }
                            else -> launch(true)
                        }
                    }
                    dialog.show(activity.supportFragmentManager, GameFixDialogFragment.TAG)
                }
            }

            val proceedWithFirmwareAndLaunch: () -> Unit = {
                if (NativeLibrary.gameRequiresFirmware(game.programId) && !NativeLibrary.isFirmwareAvailable()) {
                    EdenMaterialDialog.builder(activity)
                        .setTitle(R.string.loader_requires_firmware)
                        .setMessage(
                            Html.fromHtml(
                                activity.getString(R.string.loader_requires_firmware_description),
                                Html.FROM_HTML_MODE_LEGACY
                            )
                        )
                        .setPositiveButton(android.R.string.ok) { _: DialogInterface?, _: Int ->
                            checkGameFixAndLaunch()
                        }
                        .setNegativeButton(android.R.string.cancel) { _, _ -> }
                        .show()
                } else {
                    checkGameFixAndLaunch()
                }
            }

            val platformRes = org.yuzu.yuzu_emu.utils.SwitchPlatformDetector.evaluateLaunch(
                activity,
                game.path,
                game.programIdHex,
                game.isSwitch2
            )
            if (platformRes.needsUserPrompt) {
                val picker = org.yuzu.yuzu_emu.fragments.SwitchVersionPickerDialogFragment.newInstance(
                    game.title,
                    game.path,
                    platformRes.recommendedSwitch2
                )
                picker.onVersionChosen = { isS2 ->
                    runCatching {
                        org.yuzu.yuzu_emu.features.settings.model.IntSetting.CONSOLE_HARDWARE_MODE.setInt(if (isS2) 2 else 1)
                    }
                    proceedWithFirmwareAndLaunch()
                }
                picker.show(activity.supportFragmentManager, org.yuzu.yuzu_emu.fragments.SwitchVersionPickerDialogFragment.TAG)
            } else {
                proceedWithFirmwareAndLaunch()
            }
        }

        fun onLongClick(game: Game): Boolean {
            try {
                val action = HomeNavigationDirections.actionGlobalPerGamePropertiesFragment(game)
                binding.root.findNavController().navigate(action)
            } catch (e: Exception) {
                Log.error("[GameAdapter] Failed to open per-game properties: ${e.message}")
            }
            return true
        }
    }
}
