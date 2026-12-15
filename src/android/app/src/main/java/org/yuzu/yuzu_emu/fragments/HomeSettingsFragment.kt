// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.fragments

import android.Manifest
import android.content.ActivityNotFoundException
import android.content.Intent
import android.net.Uri
import android.content.pm.PackageManager
import android.os.Bundle
import android.provider.DocumentsContract
import android.view.LayoutInflater
import android.view.View
import android.view.ViewGroup
import android.widget.Toast
import androidx.appcompat.app.AppCompatActivity
import androidx.core.app.ActivityCompat
import androidx.core.app.NotificationCompat
import androidx.core.app.NotificationManagerCompat
import androidx.core.view.ViewCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.view.updatePadding
import androidx.documentfile.provider.DocumentFile
import androidx.fragment.app.Fragment
import androidx.fragment.app.activityViewModels
import androidx.navigation.findNavController
import androidx.navigation.fragment.findNavController
import androidx.recyclerview.widget.GridLayoutManager
import com.google.android.material.transition.MaterialSharedAxis
import org.yuzu.yuzu_emu.HomeNavigationDirections
import org.yuzu.yuzu_emu.NativeLibrary
import org.yuzu.yuzu_emu.R
import org.yuzu.yuzu_emu.YuzuApplication
import org.yuzu.yuzu_emu.adapters.HomeSettingAdapter
import org.yuzu.yuzu_emu.databinding.FragmentHomeSettingsBinding
import org.yuzu.yuzu_emu.features.DocumentProvider
import org.yuzu.yuzu_emu.features.fetcher.SpacingItemDecoration
import org.yuzu.yuzu_emu.features.settings.model.Settings
import org.yuzu.yuzu_emu.features.settings.ui.SettingsSubscreen
import org.yuzu.yuzu_emu.model.DriverViewModel
import org.yuzu.yuzu_emu.model.HomeSetting
import org.yuzu.yuzu_emu.model.HomeSettingListItem
import org.yuzu.yuzu_emu.model.HomeViewModel
import org.yuzu.yuzu_emu.ui.main.MainActivity
import org.yuzu.yuzu_emu.utils.DirectoryInitialization
import org.yuzu.yuzu_emu.utils.FileUtil
import org.yuzu.yuzu_emu.utils.GpuDriverHelper
import org.yuzu.yuzu_emu.utils.Log
import org.yuzu.yuzu_emu.utils.LosslessScalingHelper
import org.yuzu.yuzu_emu.utils.ViewUtils.updateMargins

class HomeSettingsFragment : Fragment() {
    private var _binding: FragmentHomeSettingsBinding? = null
    private val binding get() = _binding!!

    private lateinit var mainActivity: MainActivity

    private val homeViewModel: HomeViewModel by activityViewModels()
    private val driverViewModel: DriverViewModel by activityViewModels()

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        reenterTransition = MaterialSharedAxis(MaterialSharedAxis.X, false)
    }

    override fun onCreateView(
        inflater: LayoutInflater,
        container: ViewGroup?,
        savedInstanceState: Bundle?
    ): View {
        _binding = FragmentHomeSettingsBinding.inflate(layoutInflater)
        return binding.root
    }

    override fun onViewCreated(view: View, savedInstanceState: Bundle?) {
        super.onViewCreated(view, savedInstanceState)
        homeViewModel.setStatusBarShadeVisibility(visible = false)
        mainActivity = requireActivity() as MainActivity
        binding.toolbarHomeSettings.setNavigationOnClickListener {
            findNavController().popBackStack()
        }
        binding.toolbarHomeSettings.title = getString(R.string.preferences_settings)

        val itemsList = mutableListOf<HomeSettingListItem>()

        // 1. Быстрая настройка и профили (Quick Setup & Profiles)
        itemsList.add(HomeSettingListItem.CategoryHeader(1, R.string.home_cat_quick_setup, R.drawable.ic_storm_folder))
        itemsList.add(HomeSettingListItem.OptionItem(
            HomeSetting(
                R.string.settings_profiles_title,
                R.string.settings_profiles_description,
                R.drawable.ic_storm_profiles,
                {
                    SettingsProfilesDialogFragment.newInstance()
                        .show(parentFragmentManager, SettingsProfilesDialogFragment.TAG)
                }
            )
        ))
        itemsList.add(HomeSettingListItem.OptionItem(
            HomeSetting(
                R.string.auto_optimization_wizard_title,
                R.string.auto_optimization_wizard_description,
                R.drawable.ic_storm_gear,
                {
                    AutoOptimizationDialogFragment.newInstance()
                        .show(parentFragmentManager, AutoOptimizationDialogFragment.TAG)
                }
            )
        ))
        itemsList.add(HomeSettingListItem.OptionItem(
            HomeSetting(
                R.string.storm_games_world,
                R.string.storm_games_world_description,
                R.drawable.ic_storm_network,
                {
                    try {
                        val dialog = org.yuzu.yuzu_emu.fragments.StormGamesWorldDialogFragment.newInstance()
                        dialog.show(parentFragmentManager, org.yuzu.yuzu_emu.fragments.StormGamesWorldDialogFragment.TAG)
                    } catch (e: Exception) {
                        Toast.makeText(requireContext(), R.string.storm_games_world, Toast.LENGTH_SHORT).show()
                    }
                }
            )
        ))

        // 2. Производительность, графика и драйверы (Performance, Graphics & Drivers)
        itemsList.add(HomeSettingListItem.CategoryHeader(2, R.string.home_cat_performance_graphics, R.drawable.ic_storm_graphics))
        itemsList.add(HomeSettingListItem.OptionItem(
            HomeSetting(
                R.string.advanced_settings,
                R.string.settings_description,
                R.drawable.ic_storm_settings,
                {
                    val action = HomeNavigationDirections.actionGlobalSettingsActivity(
                        null,
                        Settings.MenuTag.SECTION_ROOT
                    )
                    binding.root.findNavController().navigate(action)
                }
            )
        ))
        itemsList.add(HomeSettingListItem.OptionItem(
            HomeSetting(
                R.string.gpu_driver_manager,
                R.string.install_gpu_driver_description,
                R.drawable.ic_storm_gamefix,
                {
                    val action = HomeNavigationDirections.actionGlobalSettingsSubscreenActivity(
                        SettingsSubscreen.DRIVER_MANAGER,
                        null
                    )
                    binding.root.findNavController().navigate(action)
                },
                { true },
                R.string.custom_driver_not_supported,
                R.string.custom_driver_not_supported_description,
                driverViewModel.selectedDriverTitle
            )
        ))
        LosslessScalingHelper.refreshStatus()
        itemsList.add(HomeSettingListItem.OptionItem(
            HomeSetting(
                R.string.lossless_scaling,
                R.string.lossless_scaling_description,
                R.drawable.ic_storm_graphics,
                {
                    val action = HomeNavigationDirections.actionGlobalSettingsSubscreenActivity(
                        SettingsSubscreen.LOSSLESS_MANAGER,
                        null
                    )
                    binding.root.findNavController().navigate(action)
                },
                { true },
                0,
                0,
                LosslessScalingHelper.statusText
            )
        ))
        if (GpuDriverHelper.isAdrenoGpu()) {
            itemsList.add(HomeSettingListItem.OptionItem(
                HomeSetting(
                    R.string.freedreno_settings_title,
                    R.string.gpu_driver_settings,
                    R.drawable.ic_storm_gear,
                    {
                        val action = HomeNavigationDirections.actionGlobalSettingsSubscreenActivity(
                            SettingsSubscreen.FREEDRENO_SETTINGS,
                            null
                        )
                        binding.root.findNavController().navigate(action)
                    }
                )
            ))
        }

        // 3. Система, управление и звук (System, Input & Audio)
        itemsList.add(HomeSettingListItem.CategoryHeader(3, R.string.home_cat_system_input, R.drawable.ic_storm_controls))
        itemsList.add(HomeSettingListItem.OptionItem(
            HomeSetting(
                R.string.preferences_controls,
                R.string.preferences_controls_description,
                R.drawable.ic_storm_controls,
                {
                    val action = HomeNavigationDirections.actionGlobalSettingsActivity(
                        null,
                        Settings.MenuTag.SECTION_INPUT
                    )
                    binding.root.findNavController().navigate(action)
                }
            )
        ))
        itemsList.add(HomeSettingListItem.OptionItem(
            HomeSetting(
                R.string.profile_manager,
                R.string.profile_manager_description,
                R.drawable.ic_storm_profiles,
                {
                    val action = HomeNavigationDirections.actionGlobalSettingsSubscreenActivity(
                        SettingsSubscreen.PROFILE_MANAGER,
                        null
                    )
                    binding.root.findNavController().navigate(action)
                }
            )
        ))
        itemsList.add(HomeSettingListItem.OptionItem(
            HomeSetting(
                R.string.multiplayer,
                R.string.multiplayer_description,
                R.drawable.ic_storm_network,
                {
                    mainActivity.displayMultiplayerDialog()
                }
            )
        ))
        itemsList.add(HomeSettingListItem.OptionItem(
            HomeSetting(
                R.string.applets,
                R.string.applets_description,
                R.drawable.ic_storm_system,
                {
                    val action = HomeNavigationDirections.actionGlobalSettingsSubscreenActivity(
                        SettingsSubscreen.APPLET_LAUNCHER,
                        null
                    )
                    binding.root.findNavController().navigate(action)
                },
                { NativeLibrary.isFirmwareAvailable() },
                R.string.applets_error_firmware,
                R.string.applets_error_description
            )
        ))
        itemsList.add(HomeSettingListItem.OptionItem(
            HomeSetting(
                R.string.amiibo_database_title,
                R.string.amiibo_database_description,
                R.drawable.ic_storm_amiibo,
                {
                    AmiiboDialogFragment.newInstance(isEmulating = false)
                        .show(parentFragmentManager, AmiiboDialogFragment.TAG)
                }
            )
        ))

        // 4. Каталог, папки и хранилище (Catalog, Folders & Storage)
        itemsList.add(HomeSettingListItem.CategoryHeader(4, R.string.home_cat_catalog_storage, R.drawable.ic_storm_folder))
        itemsList.add(HomeSettingListItem.OptionItem(
            HomeSetting(
                R.string.manage_game_folders,
                R.string.select_games_folder_description,
                R.drawable.ic_storm_folder,
                {
                    val action = HomeNavigationDirections.actionGlobalSettingsSubscreenActivity(
                        SettingsSubscreen.GAME_FOLDERS,
                        null
                    )
                    binding.root.findNavController().navigate(action)
                }
            )
        ))
        itemsList.add(HomeSettingListItem.OptionItem(
            HomeSetting(
                R.string.open_user_folder,
                R.string.open_user_folder_description,
                R.drawable.ic_storm_folder,
                { openFileManager() }
            )
        ))
        itemsList.add(HomeSettingListItem.OptionItem(
            HomeSetting(
                R.string.verify_installed_content,
                R.string.verify_installed_content_description,
                R.drawable.ic_storm_firmware,
                {
                    ProgressDialogFragment.newInstance(
                        requireActivity(),
                        titleId = R.string.verifying,
                        cancellable = true
                    ) { progressCallback, _ ->
                        val result = NativeLibrary.verifyInstalledContents(progressCallback)
                        return@newInstance if (progressCallback.invoke(100, 100)) {
                            MessageDialogFragment.newInstance(
                                titleId = R.string.verify_no_result,
                                descriptionId = R.string.verify_no_result_description
                            )
                        } else if (result.isEmpty()) {
                            MessageDialogFragment.newInstance(
                                titleId = R.string.verify_success,
                                descriptionId = R.string.operation_completed_successfully
                            )
                        } else {
                            val failedNames = result.joinToString("\n")
                            val errorMessage = YuzuApplication.appContext.getString(
                                R.string.verification_failed_for,
                                failedNames
                            )
                            MessageDialogFragment.newInstance(
                                titleId = R.string.verify_failure,
                                descriptionString = errorMessage
                            )
                        }
                    }.show(parentFragmentManager, ProgressDialogFragment.TAG)
                }
            )
        ))
        itemsList.add(HomeSettingListItem.OptionItem(
            HomeSetting(
                R.string.manage_yuzu_data,
                R.string.manage_yuzu_data_description,
                R.drawable.ic_storm_download,
                {
                    val action = HomeNavigationDirections.actionGlobalSettingsSubscreenActivity(
                        SettingsSubscreen.INSTALLABLE,
                        null
                    )
                    binding.root.findNavController().navigate(action)
                }
            )
        ))

        // 5. Данные, диагностика и информация (Diagnostics, Logs & About)
        itemsList.add(HomeSettingListItem.CategoryHeader(5, R.string.home_cat_diagnostics_about, R.drawable.ic_storm_system))
        itemsList.add(HomeSettingListItem.OptionItem(
            HomeSetting(
                R.string.system_information,
                R.string.system_information_description,
                R.drawable.ic_storm_system,
                {
                    SystemInfoDialogFragment.newInstance()
                        .show(parentFragmentManager, SystemInfoDialogFragment.TAG)
                }
            )
        ))
        itemsList.add(HomeSettingListItem.OptionItem(
            HomeSetting(
                R.string.share_log,
                R.string.share_log_description,
                R.drawable.ic_storm_info,
                { shareLog() }
            )
        ))
        itemsList.add(HomeSettingListItem.OptionItem(
            HomeSetting(
                R.string.share_gpu_log,
                R.string.share_gpu_log_description,
                R.drawable.ic_storm_graphics,
                { shareGpuLog() }
            )
        ))
        itemsList.add(HomeSettingListItem.OptionItem(
            HomeSetting(
                R.string.app_settings,
                R.string.app_settings_description,
                R.drawable.ic_storm_settings,
                {
                    val action = HomeNavigationDirections.actionGlobalSettingsActivity(
                        null,
                        Settings.MenuTag.SECTION_APP_SETTINGS
                    )
                    binding.root.findNavController().navigate(action)
                }
            )
        ))
        itemsList.add(HomeSettingListItem.OptionItem(
            HomeSetting(
                R.string.about,
                R.string.about_description,
                R.drawable.ic_storm_info,
                {
                    val action = HomeNavigationDirections.actionGlobalSettingsSubscreenActivity(
                        SettingsSubscreen.ABOUT,
                        null
                    )
                    binding.root.findNavController().navigate(action)
                }
            )
        ))

        val homeAdapter = HomeSettingAdapter(
            requireActivity() as AppCompatActivity,
            viewLifecycleOwner,
            itemsList
        )
        val gridLayoutManager = GridLayoutManager(requireContext(), resources.getInteger(R.integer.grid_columns))
        gridLayoutManager.spanSizeLookup = object : GridLayoutManager.SpanSizeLookup() {
            override fun getSpanSize(position: Int): Int {
                return if (homeAdapter.getItemViewType(position) == HomeSettingAdapter.VIEW_TYPE_HEADER) {
                    gridLayoutManager.spanCount
                } else {
                    1
                }
            }
        }

        binding.homeSettingsList.apply {
            layoutManager = gridLayoutManager
            adapter = homeAdapter
            val spacing = resources.getDimensionPixelSize(R.dimen.spacing_small)
            addItemDecoration(SpacingItemDecoration(spacing))
        }

        setInsets()
    }

    override fun onStart() {
        super.onStart()
        exitTransition = null
    }

    override fun onResume() {
        super.onResume()
        driverViewModel.updateDriverNameForGame(null)
        LosslessScalingHelper.refreshStatus()
    }

    override fun onDestroyView() {
        super.onDestroyView()
        _binding = null
    }

    private fun openFileManager() {
        // First, try to open the user data folder directly
        try {
            startActivity(getFileManagerIntentOnDocumentProvider(Intent.ACTION_VIEW))
            return
        } catch (err: ActivityNotFoundException) { org.yuzu.yuzu_emu.utils.Log.warning("[HomeSettingsFragment] ${err.message ?: "error"}")
        }

        try {
            startActivity(getFileManagerIntentOnDocumentProvider("android.provider.action.BROWSE"))
            return
        } catch (err: ActivityNotFoundException) { org.yuzu.yuzu_emu.utils.Log.warning("[HomeSettingsFragment] ${err.message ?: "error"}")
        }

        // Just try to open the file manager, try the package name used on "normal" phones
        try {
            startActivity(getFileManagerIntent("com.google.android.documentsui"))
            showNoLinkNotification()
            return
        } catch (err: ActivityNotFoundException) { org.yuzu.yuzu_emu.utils.Log.warning("[HomeSettingsFragment] ${err.message ?: "error"}")
        }

        try {
            // Next, try the AOSP package name
            startActivity(getFileManagerIntent("com.android.documentsui"))
            showNoLinkNotification()
            return
        } catch (err: ActivityNotFoundException) { org.yuzu.yuzu_emu.utils.Log.warning("[HomeSettingsFragment] ${err.message ?: "error"}")
        }

        Toast.makeText(
            requireContext(),
            resources.getString(R.string.no_file_manager),
            Toast.LENGTH_LONG
        ).show()
    }

    private fun getFileManagerIntent(packageName: String): Intent {
        // Fragile, but some phones don't expose the system file manager in any better way
        val intent = Intent(Intent.ACTION_MAIN)
        intent.setClassName(packageName, "com.android.documentsui.files.FilesActivity")
        intent.flags = Intent.FLAG_ACTIVITY_NEW_TASK
        return intent
    }

    private fun getFileManagerIntentOnDocumentProvider(action: String): Intent {
        val authority = "${requireContext().packageName}.user"
        val intent = Intent(action)
        intent.addCategory(Intent.CATEGORY_DEFAULT)
        intent.data = DocumentsContract.buildRootUri(authority, DocumentProvider.ROOT_ID)
        intent.addFlags(
            Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION or
                Intent.FLAG_GRANT_PREFIX_URI_PERMISSION or
                Intent.FLAG_GRANT_WRITE_URI_PERMISSION
        )
        return intent
    }

    private fun showNoLinkNotification() {
        val builder = NotificationCompat.Builder(
            requireContext(),
            getString(R.string.notice_notification_channel_id)
        )
            .setSmallIcon(R.drawable.ic_stat_notification_logo)
            .setContentTitle(getString(R.string.notification_no_directory_link))
            .setContentText(getString(R.string.notification_no_directory_link_description))
            .setPriority(NotificationCompat.PRIORITY_HIGH)
            .setAutoCancel(true)
        // TODO: Make the click action for this notification lead to a help article

        with(NotificationManagerCompat.from(requireContext())) {
            if (ActivityCompat.checkSelfPermission(
                    requireContext(),
                    Manifest.permission.POST_NOTIFICATIONS
                ) != PackageManager.PERMISSION_GRANTED
            ) {
                Toast.makeText(
                    requireContext(),
                    resources.getString(R.string.notification_permission_not_granted),
                    Toast.LENGTH_LONG
                ).show()
                return
            }
            notify(0, builder.build())
        }
    }

    // Share the current log if we just returned from a game but share the old log
    // if we just started the app and the old log exists.
    private fun shareLog() {
        val userDirStr: String? = DirectoryInitialization.userDirectory
        val logCandidates = listOf(
            "storm_switch.txt",
            "storm_switch.txt.old.txt",
            "storm_switch_log.txt",
            "storm_switch_log.txt.old.txt",
            "storm_eden_log.txt",
            "eden_log.txt",
            "yuzu_log.txt"
        )

        var targetFile: java.io.File? = null
        val baseDir: java.io.File = if (!userDirStr.isNullOrEmpty()) java.io.File(userDirStr) else requireContext().filesDir
        val logDir = java.io.File(baseDir, "log")
        if (!logDir.exists()) {
            logDir.mkdirs()
        }
        for (candidate in logCandidates) {
            val f = java.io.File(logDir, candidate)
            if (f.exists() && f.length() > 0) {
                targetFile = f
                break
            }
        }
        if (targetFile == null) {
            val f = java.io.File(logDir, "storm_switch.txt")
            try {
                f.writeText(buildString {
                    appendLine("=== STORM SWITCH ${NativeLibrary.getBuildVersion()} Debug Log ===")
                    appendLine("Date: ${java.util.Date()}")
                    appendLine("Device: ${android.os.Build.MANUFACTURER} ${android.os.Build.MODEL} (${android.os.Build.DEVICE})")
                    appendLine("Android OS: ${android.os.Build.VERSION.RELEASE} (API ${android.os.Build.VERSION.SDK_INT})")
                    appendLine("CPU: ${NativeLibrary.getCpuSummary()}")
                    appendLine("GPU Model: ${try { NativeLibrary.getGpuModel() } catch (_: Exception) { "Unknown" }}")
                    appendLine("Vulkan API: ${try { NativeLibrary.getVulkanApiVersion() } catch (_: Exception) { "Unknown" }}")
                    appendLine("Vulkan Driver: ${try { NativeLibrary.getVulkanDriverVersion() } catch (_: Exception) { "Unknown" }}")
                    appendLine("Status: Ready / Operational")
                })
                targetFile = f
            } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[HomeSettingsFragment] ${err.message ?: "error"}") }
        }

        if (targetFile != null && targetFile.exists()) {
            try {
                val cacheLogDir = java.io.File(requireContext().cacheDir, "logs")
                if (!cacheLogDir.exists()) {
                    cacheLogDir.mkdirs()
                }
                val shareableFile = java.io.File(cacheLogDir, targetFile.name)
                targetFile.copyTo(shareableFile, overwrite = true)
                val uri = androidx.core.content.FileProvider.getUriForFile(
                    requireContext(),
                    "${requireContext().packageName}.provider",
                    shareableFile
                )
                val intent = Intent(Intent.ACTION_SEND).apply {
                    setDataAndType(uri, FileUtil.TEXT_PLAIN)
                    putExtra(Intent.EXTRA_STREAM, uri)
                    addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
                }
                startActivity(Intent.createChooser(intent, getText(R.string.share_log)))
            } catch (e: Exception) {
                Toast.makeText(requireContext(), e.localizedMessage ?: "Error sharing log", Toast.LENGTH_SHORT).show()
            }
        } else {
            Toast.makeText(
                requireContext(),
                getText(R.string.share_log_missing),
                Toast.LENGTH_SHORT
            ).show()
        }
    }

    private fun shareGpuLog() {
        val userDirStr: String? = DirectoryInitialization.userDirectory
        val gpuLogCandidates = listOf(
            "storm_switch_gpu.log",
            "storm_switch_gpu.log.old.txt",
            "gpu.log",
            "freedreno.log"
        )

        var targetFile: java.io.File? = null
        val baseDir: java.io.File = if (!userDirStr.isNullOrEmpty()) java.io.File(userDirStr) else requireContext().filesDir
        val logDir = java.io.File(baseDir, "log")
        if (!logDir.exists()) {
            logDir.mkdirs()
        }
        for (candidate in gpuLogCandidates) {
            val f = java.io.File(logDir, candidate)
            if (f.exists() && f.length() > 0) {
                targetFile = f
                break
            }
        }
        if (targetFile == null) {
            val f = java.io.File(logDir, "storm_switch_gpu.log")
            try {
                f.writeText(buildString {
                    appendLine("=== STORM SWITCH ${NativeLibrary.getBuildVersion()} GPU Log ===")
                    appendLine("Date: ${java.util.Date()}")
                    appendLine("GPU Model: ${try { NativeLibrary.getGpuModel() } catch (_: Exception) { "Unknown" }}")
                    appendLine("Vulkan API: ${try { NativeLibrary.getVulkanApiVersion() } catch (_: Exception) { "Unknown" }}")
                    appendLine("Vulkan Driver: ${try { NativeLibrary.getVulkanDriverVersion() } catch (_: Exception) { "Unknown" }}")
                    appendLine("Driver Hook: Active")
                })
                targetFile = f
            } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[HomeSettingsFragment] ${err.message ?: "error"}") }
        }

        if (targetFile != null && targetFile.exists()) {
            try {
                val cacheLogDir = java.io.File(requireContext().cacheDir, "logs")
                if (!cacheLogDir.exists()) {
                    cacheLogDir.mkdirs()
                }
                val shareableFile = java.io.File(cacheLogDir, targetFile.name)
                targetFile.copyTo(shareableFile, overwrite = true)
                val uri = androidx.core.content.FileProvider.getUriForFile(
                    requireContext(),
                    "${requireContext().packageName}.provider",
                    shareableFile
                )
                val intent = Intent(Intent.ACTION_SEND).apply {
                    setDataAndType(uri, FileUtil.TEXT_PLAIN)
                    putExtra(Intent.EXTRA_STREAM, uri)
                    addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
                }
                startActivity(Intent.createChooser(intent, getText(R.string.share_gpu_log)))
            } catch (e: Exception) {
                Toast.makeText(requireContext(), e.localizedMessage ?: "Error sharing GPU log", Toast.LENGTH_SHORT).show()
            }
        } else {
            Toast.makeText(
                requireContext(),
                getText(R.string.share_gpu_log_missing),
                Toast.LENGTH_SHORT
            ).show()
        }
    }

    private fun setInsets() =
        ViewCompat.setOnApplyWindowInsetsListener(binding.root) { _, windowInsets ->
            val barInsets = windowInsets.getInsets(WindowInsetsCompat.Type.systemBars())
            val cutoutInsets = windowInsets.getInsets(WindowInsetsCompat.Type.displayCutout())

            binding.appbarHomeSettings.updateMargins(
                left = barInsets.left + cutoutInsets.left,
                right = barInsets.right + cutoutInsets.right
            )

            binding.scrollViewSettings.updatePadding(
                bottom = barInsets.bottom
            )

            binding.homeSettingsList.updatePadding(
                left = barInsets.left + cutoutInsets.left,
                right = barInsets.right + cutoutInsets.right
            )

            windowInsets
        }
}
