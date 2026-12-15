// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.fragments

import android.content.Intent
import android.content.pm.ShortcutInfo
import android.content.pm.ShortcutManager
import android.os.Bundle
import android.provider.DocumentsContract
import android.view.LayoutInflater
import android.view.View
import android.view.ViewGroup
import android.widget.Toast
import androidx.activity.result.contract.ActivityResultContracts
import androidx.core.view.ViewCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.view.updatePadding
import androidx.documentfile.provider.DocumentFile
import androidx.fragment.app.Fragment
import androidx.fragment.app.activityViewModels
import androidx.lifecycle.lifecycleScope
import androidx.navigation.findNavController
import androidx.navigation.fragment.navArgs
import androidx.recyclerview.widget.StaggeredGridLayoutManager
import com.google.android.material.transition.MaterialSharedAxis
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import org.yuzu.yuzu_emu.HomeNavigationDirections
import org.yuzu.yuzu_emu.NativeLibrary
import org.yuzu.yuzu_emu.R
import org.yuzu.yuzu_emu.YuzuApplication
import org.yuzu.yuzu_emu.adapters.GamePropertiesAdapter
import org.yuzu.yuzu_emu.databinding.FragmentGamePropertiesBinding
import org.yuzu.yuzu_emu.features.DocumentProvider
import org.yuzu.yuzu_emu.features.settings.model.Settings
import org.yuzu.yuzu_emu.features.settings.ui.SettingsSubscreen
import org.yuzu.yuzu_emu.model.AddonViewModel
import org.yuzu.yuzu_emu.model.DriverViewModel
import org.yuzu.yuzu_emu.model.GameFixDatabase
import org.yuzu.yuzu_emu.model.GameProperty
import org.yuzu.yuzu_emu.model.GamesViewModel
import org.yuzu.yuzu_emu.model.HomeViewModel
import org.yuzu.yuzu_emu.model.InstallableProperty
import org.yuzu.yuzu_emu.model.SubMenuPropertySecondaryAction
import org.yuzu.yuzu_emu.model.SubmenuProperty
import org.yuzu.yuzu_emu.model.TaskState
import org.yuzu.yuzu_emu.utils.DirectoryInitialization
import org.yuzu.yuzu_emu.utils.FileUtil
import org.yuzu.yuzu_emu.utils.GameHelper
import org.yuzu.yuzu_emu.utils.GameIconUtils
import org.yuzu.yuzu_emu.utils.GpuDriverHelper
import org.yuzu.yuzu_emu.utils.MemoryUtil
import org.yuzu.yuzu_emu.utils.ViewUtils.marquee
import org.yuzu.yuzu_emu.utils.ViewUtils.updateMargins
import org.yuzu.yuzu_emu.utils.collect
import java.io.BufferedOutputStream
import java.io.File

class GamePropertiesFragment : Fragment() {
    private var _binding: FragmentGamePropertiesBinding? = null
    private val binding get() = _binding!!

    private val homeViewModel: HomeViewModel by activityViewModels()
    private val gamesViewModel: GamesViewModel by activityViewModels()
    private val addonViewModel: AddonViewModel by activityViewModels()
    private val driverViewModel: DriverViewModel by activityViewModels()

    private val args by navArgs<GamePropertiesFragmentArgs>()
    private var pendingNxspackMerge = false

    private val exportNxspackLauncher = registerForActivityResult(
        ActivityResultContracts.CreateDocument("application/octet-stream")
    ) { resultUri ->
        if (resultUri == null) {
            return@registerForActivityResult
        }
        val appContext = requireContext().applicationContext
        val programIdHex = args.game.programIdHex
        viewLifecycleOwner.lifecycleScope.launch {
            val statusMsg = withContext(Dispatchers.IO) {
                val tmpFile = File(appContext.cacheDir, "${programIdHex}_export.nxspack")
                try {
                    val res = NativeLibrary.exportNxspack(programIdHex, tmpFile.absolutePath)
                    val ok = res.startsWith("1|")
                    val msg = res.substringAfter("|", res)
                    if (!ok || !tmpFile.exists()) {
                        return@withContext "${getString(R.string.export_failed)}: $msg"
                    }
                    appContext.contentResolver.openOutputStream(resultUri)?.use { out ->
                        tmpFile.inputStream().use { inp -> inp.copyTo(out) }
                    } ?: return@withContext getString(R.string.export_failed)
                    msg.ifEmpty { getString(R.string.export_success) }
                } catch (e: Exception) {
                    "${getString(R.string.export_failed)}: ${e.message}"
                } finally {
                    tmpFile.delete()
                }
            }
            if (isAdded) {
                Toast.makeText(requireContext(), statusMsg, Toast.LENGTH_LONG).show()
            }
        }
    }

    private val importNxspackLauncher = registerForActivityResult(
        ActivityResultContracts.OpenDocument()
    ) { resultUri ->
        if (resultUri == null) {
            return@registerForActivityResult
        }
        val appContext = requireContext().applicationContext
        val programIdHex = args.game.programIdHex
        val mergeMode = pendingNxspackMerge
        viewLifecycleOwner.lifecycleScope.launch {
            val (ok, statusMsg) = withContext(Dispatchers.IO) {
                val tmpFile = File(appContext.cacheDir, "${programIdHex}_import.nxspack")
                try {
                    appContext.contentResolver.openInputStream(resultUri)?.use { inp ->
                        tmpFile.outputStream().use { out -> inp.copyTo(out) }
                    } ?: return@withContext false to getString(R.string.import_failed)
                    val res = NativeLibrary.importNxspack(programIdHex, tmpFile.absolutePath, mergeMode)
                    val isOk = res.startsWith("1|")
                    val msg = res.substringAfter("|", res)
                    isOk to (if (isOk) msg.ifEmpty { getString(R.string.import_success) } else "${getString(R.string.import_failed)}: $msg")
                } catch (e: Exception) {
                    false to "${getString(R.string.import_failed)}: ${e.message}"
                } finally {
                    tmpFile.delete()
                }
            }
            if (isAdded) {
                Toast.makeText(requireContext(), statusMsg, Toast.LENGTH_LONG).show()
                if (ok) {
                    homeViewModel.reloadPropertiesList(true)
                }
            }
        }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        enterTransition = MaterialSharedAxis(MaterialSharedAxis.Y, true)
        returnTransition = MaterialSharedAxis(MaterialSharedAxis.Y, false)
        reenterTransition = MaterialSharedAxis(MaterialSharedAxis.X, false)
    }

    override fun onCreateView(
        inflater: LayoutInflater,
        container: ViewGroup?,
        savedInstanceState: Bundle?
    ): View {
        _binding = FragmentGamePropertiesBinding.inflate(layoutInflater)
        return binding.root
    }

    override fun onViewCreated(view: View, savedInstanceState: Bundle?) {
        super.onViewCreated(view, savedInstanceState)
        try {
            homeViewModel.setStatusBarShadeVisibility(true)

            binding.buttonBack.setOnClickListener {
                view.findNavController().popBackStack()
            }

            val shortcutManager = requireActivity().getSystemService(ShortcutManager::class.java)
            binding.buttonShortcut.isEnabled = shortcutManager?.isRequestPinShortcutSupported == true
            binding.buttonShortcut.setOnClickListener {
                if (shortcutManager == null) return@setOnClickListener
                viewLifecycleOwner.lifecycleScope.launch {
                    withContext(Dispatchers.IO) {
                        try {
                            val shortcut = ShortcutInfo.Builder(requireContext(), args.game.title)
                                .setShortLabel(args.game.title)
                                .setIcon(
                                    GameIconUtils.getShortcutIcon(requireActivity(), args.game)
                                        .toIcon(requireContext())
                                )
                                .setIntent(args.game.launchIntent)
                                .build()
                            shortcutManager.requestPinShortcut(shortcut, null)
                        } catch (e: Exception) {
                            org.yuzu.yuzu_emu.utils.Log.error("[GamePropertiesFragment] Failed to pin shortcut: ${e.message}")
                        }
                    }
                }
            }

            GameIconUtils.loadGameIcon(args.game, binding.imageGameScreen)
            binding.title.text = args.game.title
            binding.title.marquee()

            getPlayTime()

            binding.buttonStart.setOnClickListener {
                try {
                    val dialog = GameFixDialogFragment.newInstance(args.game) { mode ->
                        if (mode != GameFixDatabase.LaunchMode.CANCEL) {
                            val action = HomeNavigationDirections.actionGlobalEmulationActivity(
                                args.game,
                                mode != GameFixDatabase.LaunchMode.GLOBAL
                            )
                            binding.root.findNavController().navigate(action)
                        }
                    }
                    dialog.show(childFragmentManager, GameFixDialogFragment.TAG)
                } catch (e: Exception) {
                    org.yuzu.yuzu_emu.utils.Log.error("[GamePropertiesFragment] Failed to show GameFixDialogFragment: ${e.message}")
                }
            }

            if (GameHelper.cachedGameList.isEmpty()) {
                binding.buttonStart.isEnabled = false
                viewLifecycleOwner.lifecycleScope.launch {
                    withContext(Dispatchers.IO) {
                        try {
                            GameHelper.restoreContentForGame(args.game)
                        } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[GamePropertiesFragment] ${err.message ?: "error"}") }
                    }
                    if (_binding == null) {
                        return@launch
                    }
                    try {
                        addonViewModel.onAddonsViewStarted(args.game)
                    } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[GamePropertiesFragment] ${err.message ?: "error"}") }
                    binding.buttonStart.isEnabled = true
                }
            }

            reloadList()

            homeViewModel.openImportSaves.collect(
                viewLifecycleOwner,
                resetState = { homeViewModel.setOpenImportSaves(false) }
            ) { if (it) importSaves.launch(arrayOf("application/zip")) }
            homeViewModel.reloadPropertiesList.collect(
                viewLifecycleOwner,
                resetState = { homeViewModel.reloadPropertiesList(false) }
            ) { if (it) reloadList() }

            setInsets()
        } catch (e: Exception) {
            org.yuzu.yuzu_emu.utils.Log.error("[GamePropertiesFragment] Error in onViewCreated: ${e.message}")
        }
    }

    override fun onDestroy() {
        val isChangingConfigurations = activity?.isChangingConfigurations == true
        super.onDestroy()
        if (!isChangingConfigurations) {
            gamesViewModel.reloadGames(true)
        }
    }

    private fun getPlayTime() {
        if (_binding == null) return
        try {
            binding.playtime.text = buildString {
                val playTimeSeconds = try {
                    NativeLibrary.playTimeManagerGetPlayTime(args.game.programIdHex)
                } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[GamePropertiesFragment] ${err.message ?: "error"}")
                    0L
                }

                val hours = playTimeSeconds / 3600
                val minutes = (playTimeSeconds % 3600) / 60
                val seconds = playTimeSeconds % 60

                val readablePlayTime = when {
                    hours > 0 -> "$hours${getString(R.string.hours_abbr)} $minutes${getString(R.string.minutes_abbr)} $seconds${getString(R.string.seconds_abbr)}"
                    minutes > 0 -> "$minutes${getString(R.string.minutes_abbr)} $seconds${getString(R.string.seconds_abbr)}"
                    else -> "$seconds${getString(R.string.seconds_abbr)}"
                }

                append(getString(R.string.playtime) + " " + readablePlayTime)
            }

            binding.playtime.setOnClickListener {
                showEditPlaytimeDialog()
            }
        } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[GamePropertiesFragment] ${err.message ?: "error"}") }
    }

    private fun showEditPlaytimeDialog() {
        val dialogView = layoutInflater.inflate(R.layout.dialog_edit_playtime, null)
        val hoursLayout =
            dialogView.findViewById<com.google.android.material.textfield.TextInputLayout>(R.id.layout_hours)
        val minutesLayout =
            dialogView.findViewById<com.google.android.material.textfield.TextInputLayout>(R.id.layout_minutes)
        val secondsLayout =
            dialogView.findViewById<com.google.android.material.textfield.TextInputLayout>(R.id.layout_seconds)
        val hoursInput =
            dialogView.findViewById<com.google.android.material.textfield.TextInputEditText>(R.id.input_hours)
        val minutesInput =
            dialogView.findViewById<com.google.android.material.textfield.TextInputEditText>(R.id.input_minutes)
        val secondsInput =
            dialogView.findViewById<com.google.android.material.textfield.TextInputEditText>(R.id.input_seconds)

        val playTimeSeconds = try {
            NativeLibrary.playTimeManagerGetPlayTime(args.game.programIdHex)
        } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[GamePropertiesFragment] ${err.message ?: "error"}")
            0L
        }
        val hours = playTimeSeconds / 3600
        val minutes = (playTimeSeconds % 3600) / 60
        val seconds = playTimeSeconds % 60

        hoursInput.setText(hours.toString())
        minutesInput.setText(minutes.toString())
        secondsInput.setText(seconds.toString())

        val dialog = com.google.android.material.dialog.MaterialAlertDialogBuilder(requireContext())
            .setTitle(R.string.edit_playtime)
            .setView(dialogView)
            .setPositiveButton(android.R.string.ok, null)
            .setNegativeButton(android.R.string.cancel, null)
            .create()

        dialog.setOnShowListener {
            val positiveButton = dialog.getButton(android.app.AlertDialog.BUTTON_POSITIVE)
            positiveButton.setOnClickListener {
                hoursLayout.error = null
                minutesLayout.error = null
                secondsLayout.error = null

                val hoursText = hoursInput.text.toString()
                val minutesText = minutesInput.text.toString()
                val secondsText = secondsInput.text.toString()

                val hoursValue = hoursText.toLongOrNull() ?: 0
                val minutesValue = minutesText.toLongOrNull() ?: 0
                val secondsValue = secondsText.toLongOrNull() ?: 0

                var hasError = false

                // normally cant be above 9999
                if (hoursValue < 0 || hoursValue > 9999) {
                    hoursLayout.error = getString(R.string.hours_must_be_between_0_and_9999)
                    hasError = true
                }

                if (minutesValue < 0 || minutesValue > 59) {
                    minutesLayout.error = getString(R.string.minutes_must_be_between_0_and_59)
                    hasError = true
                }

                if (secondsValue < 0 || secondsValue > 59) {
                    secondsLayout.error = getString(R.string.seconds_must_be_between_0_and_59)
                    hasError = true
                }

                if (!hasError) {
                    val totalSeconds = hoursValue * 3600 + minutesValue * 60 + secondsValue
                    try {
                        NativeLibrary.playTimeManagerSetPlayTime(args.game.programIdHex, totalSeconds)
                    } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[GamePropertiesFragment] ${err.message ?: "error"}") }
                    getPlayTime()
                    Toast.makeText(
                        requireContext(),
                        R.string.playtime_updated_successfully,
                        Toast.LENGTH_SHORT
                    ).show()
                    dialog.dismiss()
                }
            }
        }

        dialog.show()
    }

    private fun reloadList() {
        _binding ?: return

        try {
            driverViewModel.updateDriverNameForGame(args.game)
        } catch (e: Exception) {
            org.yuzu.yuzu_emu.utils.Log.error("[GamePropertiesFragment] Failed to update driver name: ${e.message}")
        }
        val properties = mutableListOf<GameProperty>().apply {
            add(
                SubmenuProperty(
                    R.string.info,
                    R.string.info_description,
                    R.drawable.ic_storm_info,
                    action = {
                        val action = HomeNavigationDirections.actionGlobalSettingsSubscreenActivity(
                            SettingsSubscreen.GAME_INFO,
                            args.game
                        )
                        binding.root.findNavController().navigate(action)
                    }
                )
            )
            add(
                SubmenuProperty(
                    R.string.preferences_settings,
                    R.string.per_game_settings_description,
                    R.drawable.ic_storm_settings,
                    action = {
                        val action = HomeNavigationDirections.actionGlobalSettingsActivity(
                            args.game,
                            Settings.MenuTag.SECTION_ROOT
                        )
                        binding.root.findNavController().navigate(action)
                    },
                    secondaryActions = buildList {
                        val configExists = File(
                            DirectoryInitialization.userDirectory +
                                    "/config/custom/" + args.game.settingsName + ".ini"
                        ).exists()

                        add(SubMenuPropertySecondaryAction(
                            isShown = configExists,
                            descriptionId = R.string.import_config,
                            iconId = R.drawable.ic_import,
                            action = {
                                importConfig.launch(arrayOf("text/ini", "application/octet-stream"))
                            }
                        ))

                        add(SubMenuPropertySecondaryAction(
                            isShown = configExists,
                            descriptionId = R.string.export_config,
                            iconId = R.drawable.ic_export,
                            action = {
                                exportConfig.launch(args.game.settingsName + ".ini")
                            }
                        ))

                        add(SubMenuPropertySecondaryAction(
                            isShown = configExists,
                            descriptionId = R.string.reset_to_default,
                            iconId = R.drawable.ic_delete,
                            action = {
                                MessageDialogFragment.newInstance(
                                    activity = requireActivity(),
                                    titleId = R.string.reset_to_default,
                                    descriptionId = R.string.reset_to_default_description,
                                    positiveAction = {
                                        val configFile = File(
                                            DirectoryInitialization.userDirectory +
                                                    "/config/custom/" + args.game.settingsName + ".ini"
                                        )
                                        if (configFile.exists()) {
                                            configFile.delete()
                                        }
                                        Toast.makeText(
                                            YuzuApplication.appContext,
                                            R.string.settings_reset,
                                            Toast.LENGTH_LONG
                                        ).show()
                                        reloadList()
                                    }
                                ).show(parentFragmentManager, MessageDialogFragment.TAG)
                            }
                        ))

                        add(SubMenuPropertySecondaryAction(
                            isShown = configExists,
                            descriptionId = R.string.share_game_settings,
                            iconId = R.drawable.ic_share,
                            action = {
                                val configFile = File(
                                    DirectoryInitialization.userDirectory +
                                            "/config/custom/" + args.game.settingsName + ".ini"
                                )
                                if (configFile.exists()) {
                                    shareConfigFile(configFile)
                                }
                            }
                        ))
                    }
                )
            )

            if (!args.game.isHomebrew) {
                add(
                    SubmenuProperty(
                        R.string.add_ons,
                        R.string.add_ons_description,
                        R.drawable.ic_storm_mods,
                        action = {
                            val action =
                                HomeNavigationDirections.actionGlobalSettingsSubscreenActivity(
                                    SettingsSubscreen.ADDONS,
                                    args.game
                                )
                            binding.root.findNavController().navigate(action)
                        }
                    )
                )
                add(
                    SubmenuProperty(
                        R.string.cheats,
                        R.string.cheats_description,
                        R.drawable.ic_storm_cheats,
                        action = {
                            CheatsDialogFragment.newInstance(args.game)
                                .show(childFragmentManager, CheatsDialogFragment.TAG)
                        }
                    )
                )
                add(
                    SubmenuProperty(
                        R.string.gamebanana_mods,
                        R.string.gamebanana_mods_description,
                        R.drawable.ic_storm_download,
                        action = {
                            GameBananaDialogFragment.newInstance(args.game) {
                                addonViewModel.refreshAddons(force = true)
                            }.show(childFragmentManager, GameBananaDialogFragment.TAG)
                        }
                    )
                )
                add(
                    SubmenuProperty(
                        R.string.amiibo_database_title,
                        R.string.amiibo_database_description,
                        R.drawable.ic_storm_amiibo,
                        action = {
                            AmiiboDialogFragment.newInstance(
                                isEmulating = false,
                                gameTitle = args.game.title,
                                titleId = args.game.programId
                            ).show(
                                childFragmentManager,
                                AmiiboDialogFragment.TAG
                            )
                        }
                    )
                )
            }

            if (GpuDriverHelper.supportsCustomDriverLoading()) {
                add(
                    SubmenuProperty(
                        R.string.gpu_driver_manager,
                        R.string.install_gpu_driver_description,
                        R.drawable.ic_storm_gamefix,
                        detailsFlow = driverViewModel.selectedDriverTitle,
                        action = {
                            val action =
                                HomeNavigationDirections.actionGlobalSettingsSubscreenActivity(
                                    SettingsSubscreen.DRIVER_MANAGER,
                                    args.game
                                )
                            binding.root.findNavController().navigate(action)
                        }
                    )
                )
            }
            add(
                SubmenuProperty(
                    R.string.frame_gen,
                    R.string.frame_gen_per_game_description,
                    R.drawable.ic_duck,
                    action = {
                        val action = HomeNavigationDirections.actionGlobalSettingsActivity(
                            args.game,
                            Settings.MenuTag.SECTION_FRAME_GEN
                        )
                        binding.root.findNavController().navigate(action)
                    }
                )
            )

            if (GpuDriverHelper.isAdrenoGpu()) {
                add(
                    SubmenuProperty(
                        R.string.freedreno_per_game_title,
                        R.string.freedreno_per_game_description,
                        R.drawable.ic_storm_graphics,
                        action = {
                            val action =
                                HomeNavigationDirections.actionGlobalSettingsSubscreenActivity(
                                    SettingsSubscreen.FREEDRENO_SETTINGS,
                                    args.game
                                )
                            binding.root.findNavController().navigate(action)
                        }
                    )
                )
            }

            if (!args.game.isHomebrew) {
                add(
                    InstallableProperty(
                        R.string.save_data,
                        R.string.save_data_description,
                        R.drawable.ic_storm_save_sync,
                        {
                            MessageDialogFragment.newInstance(
                                requireActivity(),
                                titleId = R.string.import_save_warning,
                                descriptionId = R.string.import_save_warning_description,
                                positiveAction = { homeViewModel.setOpenImportSaves(true) }
                            ).show(parentFragmentManager, MessageDialogFragment.TAG)
                        },
                        if (File(args.game.saveDir).exists()) {
                            { exportSaves.launch(args.game.saveZipName) }
                        } else {
                            null
                        }
                    )
                )

                val saveDirFile = File(args.game.saveDir)
                if (saveDirFile.exists()) {
                    add(
                        SubmenuProperty(
                            R.string.delete_save_data,
                            R.string.delete_save_data_description,
                            R.drawable.ic_delete,
                            action = {
                                MessageDialogFragment.newInstance(
                                    requireActivity(),
                                    titleId = R.string.delete_save_data,
                                    descriptionId = R.string.delete_save_data_warning_description,
                                    positiveButtonTitleId = android.R.string.cancel,
                                    negativeButtonTitleId = android.R.string.ok,
                                    negativeAction = {
                                        File(args.game.saveDir).deleteRecursively()
                                        Toast.makeText(
                                            YuzuApplication.appContext,
                                            R.string.save_data_deleted_successfully,
                                            Toast.LENGTH_SHORT
                                        ).show()
                                        homeViewModel.reloadPropertiesList(true)
                                    }
                                ).show(parentFragmentManager, MessageDialogFragment.TAG)
                            }
                        )
                    )
                }

                val userDir = DirectoryInitialization.userDirectory
                val shaderDirs = mutableListOf<File>()
                if (userDir != null) {
                    val candidateNames = listOf(
                        args.game.settingsName.lowercase(),
                        args.game.settingsName.uppercase(),
                        args.game.settingsName,
                        args.game.programIdHex.lowercase(),
                        args.game.programIdHex.uppercase()
                    ).distinct()
                    for (name in candidateNames) {
                        val d = File(userDir, "cache/shader/$name")
                        if (d.exists()) shaderDirs.add(d)
                    }
                }
                val totalShaderBytes = shaderDirs.sumOf { d ->
                    try {
                        d.walkTopDown().filter { it.isFile }.map { it.length() }.sum()
                    } catch (_: Exception) {
                        0L
                    }
                }
                add(
                    SubmenuProperty(
                        R.string.game_engine_mode,
                        R.string.game_engine_mode_description,
                        R.drawable.ic_storm_gear,
                        details = {
                            if (org.yuzu.yuzu_emu.utils.GameEngine.getGameEngine(requireContext(), args.game.programIdHex) ==
                                org.yuzu.yuzu_emu.utils.GameEngine.ENGINE_BANANA_NATIVE) {
                                getString(R.string.game_engine_banana_native)
                            } else {
                                getString(R.string.game_engine_standard)
                            }
                        },
                        action = {
                            val currentMode = org.yuzu.yuzu_emu.utils.GameEngine.getGameEngine(
                                requireContext(), args.game.programIdHex
                            )
                            val options = arrayOf(
                                getString(R.string.game_engine_standard),
                                getString(R.string.game_engine_banana_native)
                            )
                            com.google.android.material.dialog.MaterialAlertDialogBuilder(requireContext())
                                .setTitle(R.string.game_engine_mode)
                                .setSingleChoiceItems(options, currentMode) { dlg, which ->
                                    org.yuzu.yuzu_emu.utils.GameEngine.setGameEngine(
                                        requireContext(), args.game.programIdHex, which
                                    )
                                    dlg.dismiss()
                                    homeViewModel.reloadPropertiesList(true)
                                }
                                .setNegativeButton(android.R.string.cancel, null)
                                .show()
                        }
                    )
                )

                add(
                    SubmenuProperty(
                        R.string.nxspack_shader_pack,
                        R.string.nxspack_shader_pack_description,
                        R.drawable.ic_save,
                        action = {
                            val actions = arrayOf(
                                getString(R.string.nxspack_export),
                                getString(R.string.nxspack_import_replace),
                                getString(R.string.nxspack_import_merge)
                            )
                            com.google.android.material.dialog.MaterialAlertDialogBuilder(requireContext())
                                .setTitle(R.string.nxspack_shader_pack)
                                .setItems(actions) { _, which ->
                                    when (which) {
                                        0 -> exportNxspackLauncher.launch("${args.game.programIdHex}.nxspack")
                                        1 -> {
                                            pendingNxspackMerge = false
                                            importNxspackLauncher.launch(arrayOf("*/*"))
                                        }
                                        2 -> {
                                            pendingNxspackMerge = true
                                            importNxspackLauncher.launch(arrayOf("*/*"))
                                        }
                                    }
                                }
                                .show()
                        }
                    )
                )

                if (shaderDirs.isNotEmpty() && totalShaderBytes > 0L) {
                    add(
                        SubmenuProperty(
                            R.string.clear_shader_cache,
                            R.string.clear_shader_cache_description,
                            R.drawable.ic_delete,
                            details = {
                                MemoryUtil.bytesToSizeUnit(totalShaderBytes.toFloat())
                            },
                            action = {
                                MessageDialogFragment.newInstance(
                                    requireActivity(),
                                    titleId = R.string.clear_shader_cache,
                                    descriptionId = R.string.clear_shader_cache_warning_description,
                                    positiveAction = {
                                        shaderDirs.forEach { runCatching { it.deleteRecursively() } }
                                        Toast.makeText(
                                            YuzuApplication.appContext,
                                            R.string.cleared_shaders_successfully,
                                            Toast.LENGTH_SHORT
                                        ).show()
                                        homeViewModel.reloadPropertiesList(true)
                                    }
                                ).show(parentFragmentManager, MessageDialogFragment.TAG)
                            }
                        )
                    )
                }
                val currentPlayTime = try {
                    NativeLibrary.playTimeManagerGetPlayTime(args.game.programIdHex)
                } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[GamePropertiesFragment] ${err.message ?: "error"}")
                    0L
                }
                if (currentPlayTime > 0) {
                    add(
                        SubmenuProperty(
                            R.string.reset_playtime,
                            R.string.reset_playtime_description,
                            R.drawable.ic_delete,
                            action = {
                                MessageDialogFragment.newInstance(
                                    requireActivity(),
                                    titleId = R.string.reset_playtime,
                                    descriptionId = R.string.reset_playtime_warning_description,
                                    positiveAction = {
                                        try {
                                            NativeLibrary.playTimeManagerResetProgramPlayTime(args.game.programIdHex)
                                        } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[GamePropertiesFragment] ${err.message ?: "error"}") }
                                        Toast.makeText(
                                            YuzuApplication.appContext,
                                            R.string.playtime_reset_successfully,
                                            Toast.LENGTH_SHORT
                                        ).show()
                                        getPlayTime()
                                        homeViewModel.reloadPropertiesList(true)
                                    }
                                ).show(parentFragmentManager, MessageDialogFragment.TAG)
                            }
                        )
                    )
                }
            }
        }
        binding.listProperties.apply {
            val spanCount = resources.getInteger(R.integer.grid_columns)
            val staggered = StaggeredGridLayoutManager(
                spanCount,
                StaggeredGridLayoutManager.VERTICAL
            ).apply {
                gapStrategy = StaggeredGridLayoutManager.GAP_HANDLING_MOVE_ITEMS_BETWEEN_SPANS
            }
            layoutManager = staggered
            adapter = GamePropertiesAdapter(viewLifecycleOwner, properties)
        }
    }

    override fun onResume() {
        super.onResume()
        try {
            driverViewModel.updateDriverNameForGame(args.game)
            getPlayTime()
            reloadList()
        } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[GamePropertiesFragment] ${err.message ?: "error"}") }
    }

    private fun setInsets() =
        ViewCompat.setOnApplyWindowInsetsListener(
            binding.root
        ) { _: View, windowInsets: WindowInsetsCompat ->
            val barInsets = windowInsets.getInsets(WindowInsetsCompat.Type.systemBars())
            val cutoutInsets = windowInsets.getInsets(WindowInsetsCompat.Type.displayCutout())

            val leftInsets = barInsets.left + cutoutInsets.left
            val rightInsets = barInsets.right + cutoutInsets.right

            val smallLayout = resources.getBoolean(R.bool.small_layout)
            if (smallLayout) {
                binding.listAll.updateMargins(left = leftInsets, right = rightInsets)
            } else {
                if (ViewCompat.getLayoutDirection(binding.root) ==
                    ViewCompat.LAYOUT_DIRECTION_LTR
                ) {
                    binding.listAll.updateMargins(right = rightInsets)
                    binding.iconLayout?.updateMargins(top = barInsets.top, left = leftInsets)
                } else {
                    binding.listAll.updateMargins(left = leftInsets)
                    binding.iconLayout?.updateMargins(top = barInsets.top, right = rightInsets)
                }
            }

            val fabSpacing = resources.getDimensionPixelSize(R.dimen.spacing_fab)
            binding.buttonStart.updateMargins(
                left = leftInsets + fabSpacing,
                right = rightInsets + fabSpacing,
                bottom = barInsets.bottom + fabSpacing
            )

            binding.layoutAll.updatePadding(
                top = barInsets.top,
                bottom = barInsets.bottom +
                    resources.getDimensionPixelSize(R.dimen.spacing_bottom_list_fab)
            )

            windowInsets
        }

    private val importSaves =
        registerForActivityResult(ActivityResultContracts.OpenDocument()) { result ->
            if (result == null) {
                return@registerForActivityResult
            }

            val savesFolder = File(args.game.saveDir)
            val cacheSaveDir = File("${requireContext().cacheDir.path}/saves/")
            cacheSaveDir.mkdir()

            ProgressDialogFragment.newInstance(
                requireActivity(),
                R.string.save_files_importing,
                false
            ) { _, _ ->
                try {
                    FileUtil.unzipToInternalStorage(result.toString(), cacheSaveDir)
                    val files = cacheSaveDir.listFiles()
                    var savesFolderFile: File? = null
                    if (files != null && files.isNotEmpty()) {
                        val savesFolderName = args.game.programIdHex
                        for (file in files) {
                            if (file.isDirectory && file.name.equals(savesFolderName, ignoreCase = true)) {
                                savesFolderFile = file
                                break
                            }
                        }
                        if (savesFolderFile == null) {
                            // If the zip contains a single directory, treat it as the save directory
                            val subDirs = files.filter { it.isDirectory }
                            if (subDirs.size == 1) {
                                savesFolderFile = subDirs[0]
                            } else if (files.any { it.isFile }) {
                                // Files extracted directly into cacheSaveDir
                                savesFolderFile = cacheSaveDir
                            }
                        }
                    }

                    if (savesFolderFile != null) {
                        val backupDir = File("${requireContext().cacheDir.path}/save_backup_${System.currentTimeMillis()}")
                        if (savesFolder.exists()) {
                            backupDir.mkdirs()
                            savesFolder.copyRecursively(backupDir, overwrite = true)
                        }
                        try {
                            savesFolder.deleteRecursively()
                            savesFolder.mkdir()
                            savesFolderFile.copyRecursively(savesFolder, overwrite = true)
                            if (savesFolderFile != cacheSaveDir) {
                                savesFolderFile.deleteRecursively()
                            }
                        } catch (e: Exception) {
                            if (backupDir.exists()) {
                                savesFolder.deleteRecursively()
                                savesFolder.mkdir()
                                backupDir.copyRecursively(savesFolder, overwrite = true)
                            }
                            throw e
                        } finally {
                            backupDir.deleteRecursively()
                        }
                    }

                    withContext(Dispatchers.Main) {
                        if (savesFolderFile == null) {
                            MessageDialogFragment.newInstance(
                                requireActivity(),
                                titleId = R.string.save_file_invalid_zip_structure,
                                descriptionId = R.string.save_file_invalid_zip_structure_description
                            ).show(parentFragmentManager, MessageDialogFragment.TAG)
                            return@withContext
                        }
                        Toast.makeText(
                            YuzuApplication.appContext,
                            getString(R.string.save_file_imported_success),
                            Toast.LENGTH_LONG
                        ).show()
                        homeViewModel.reloadPropertiesList(true)
                    }

                    cacheSaveDir.deleteRecursively()
                } catch (e: Exception) {
                    Toast.makeText(
                        YuzuApplication.appContext,
                        getString(R.string.fatal_error),
                        Toast.LENGTH_LONG
                    ).show()
                }
            }.show(parentFragmentManager, ProgressDialogFragment.TAG)
        }

    /**
     * Exports the save file located in the given folder path by creating a zip file and opening a
     * file picker to save.
     */
    private val exportSaves = registerForActivityResult(
        ActivityResultContracts.CreateDocument("application/zip")
    ) { result ->
        if (result == null) {
            return@registerForActivityResult
        }

        ProgressDialogFragment.newInstance(
            requireActivity(),
            R.string.save_files_exporting,
            false
        ) { _, _ ->
            val saveLocation = args.game.saveDir
            val zipResult = FileUtil.zipFromInternalStorage(
                File(saveLocation),
                saveLocation.replaceAfterLast("/", ""),
                BufferedOutputStream(requireContext().contentResolver.openOutputStream(result)),
                compression = false
            )
            return@newInstance when (zipResult) {
                TaskState.Completed -> getString(R.string.export_success)
                TaskState.Cancelled, TaskState.Failed -> getString(R.string.export_failed)
            }
        }.show(parentFragmentManager, ProgressDialogFragment.TAG)
    }

    /**
     * Imports an ini file from external storage to internal app directory and override per-game config
     */
    private val importConfig = registerForActivityResult(
        ActivityResultContracts.OpenDocument()
    ) { result ->
        if (result == null) {
            return@registerForActivityResult
        }

        val iniResult = FileUtil.copyUriToInternalStorage(
            sourceUri = result,
            destinationParentPath =
                DirectoryInitialization.userDirectory + "/config/custom/",
            destinationFilename = args.game.settingsName + ".ini"
        )
        if (iniResult?.exists() == true) {
            Toast.makeText(
                requireContext(),
                getString(R.string.import_success),
                Toast.LENGTH_SHORT
            ).show()
            homeViewModel.reloadPropertiesList(true)
        } else {
            Toast.makeText(
                requireContext(),
                getString(R.string.import_failed),
                Toast.LENGTH_SHORT
            ).show()
        }
    }

    /**
     * Exports game's config ini to the specified location in external storage
     */
    private val exportConfig = registerForActivityResult(
        ActivityResultContracts.CreateDocument("text/ini")
    ) { result ->
        if (result == null) {
            return@registerForActivityResult
        }

        ProgressDialogFragment.newInstance(
            requireActivity(),
            R.string.save_files_exporting,
            false
        ) { _, _ ->
            val configLocation = DirectoryInitialization.userDirectory +
                "/config/custom/" + args.game.settingsName + ".ini"

            val iniResult = FileUtil.copyToExternalStorage(
                sourcePath = configLocation,
                destUri = result
            )
            return@newInstance when (iniResult) {
                TaskState.Completed -> getString(R.string.export_success)
                TaskState.Cancelled, TaskState.Failed -> getString(R.string.export_failed)
            }
        }.show(parentFragmentManager, ProgressDialogFragment.TAG)
    }

    private fun shareConfigFile(configFile: File) {
        val file = DocumentFile.fromSingleUri(
            requireContext(),
            DocumentsContract.buildDocumentUri(
                DocumentProvider.AUTHORITY,
                "${DocumentProvider.ROOT_ID}/${configFile}"
            )
        )!!

        val intent = Intent(Intent.ACTION_SEND)
            .setDataAndType(file.uri, FileUtil.TEXT_PLAIN)
            .addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
        if (file.exists()) {
            intent.putExtra(Intent.EXTRA_STREAM, file.uri)
            startActivity(Intent.createChooser(intent, getText(R.string.share_game_settings)))
        } else {
            Toast.makeText(
                requireContext(),
                getText(R.string.share_config_failed),
                Toast.LENGTH_SHORT
            ).show()
        }
    }
}
