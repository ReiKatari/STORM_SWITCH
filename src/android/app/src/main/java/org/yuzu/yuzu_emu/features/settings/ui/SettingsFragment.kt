// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: 2023 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

package org.yuzu.yuzu_emu.features.settings.ui

import android.annotation.SuppressLint
import android.content.Intent
import android.os.Build
import android.os.Bundle
import android.os.Environment
import android.provider.Settings as AndroidSettings
import android.view.LayoutInflater
import android.view.View
import android.view.ViewGroup
import android.widget.Toast
import androidx.activity.result.contract.ActivityResultContracts
import androidx.core.view.ViewCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.view.updatePadding
import androidx.fragment.app.Fragment
import androidx.fragment.app.activityViewModels
import androidx.navigation.findNavController
import androidx.navigation.fragment.navArgs
import androidx.recyclerview.widget.LinearLayoutManager
import com.google.android.material.dialog.MaterialAlertDialogBuilder
import org.yuzu.yuzu_emu.utils.EdenMaterialDialog
import com.google.android.material.transition.MaterialSharedAxis
import org.yuzu.yuzu_emu.R
import org.yuzu.yuzu_emu.databinding.FragmentSettingsBinding
import org.yuzu.yuzu_emu.features.input.NativeInput
import org.yuzu.yuzu_emu.features.settings.model.Settings
import org.yuzu.yuzu_emu.features.settings.model.view.PathSetting
import org.yuzu.yuzu_emu.NativeLibrary
import org.yuzu.yuzu_emu.fragments.MessageDialogFragment
import org.yuzu.yuzu_emu.fragments.ProgressDialogFragment
import org.yuzu.yuzu_emu.utils.PathUtil
import org.yuzu.yuzu_emu.utils.ViewUtils.updateMargins
import org.yuzu.yuzu_emu.utils.*
import java.io.File
import androidx.core.net.toUri

class SettingsFragment : Fragment() {
    private lateinit var presenter: SettingsFragmentPresenter
    private var settingsAdapter: SettingsAdapter? = null

    private var _binding: FragmentSettingsBinding? = null
    private val binding get() = _binding!!

    private val args by navArgs<SettingsFragmentArgs>()

    private val settingsViewModel: SettingsViewModel by activityViewModels()

    private val requestAllFilesPermissionLauncher = registerForActivityResult(
        ActivityResultContracts.StartActivityForResult()
    ) {
        if (hasAllFilesPermission()) {
            showPathPickerDialog()
        } else {
            Toast.makeText(
                requireContext(),
                R.string.all_files_permission_required,
                Toast.LENGTH_LONG
            ).show()
        }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        enterTransition = MaterialSharedAxis(MaterialSharedAxis.X, true)
        returnTransition = MaterialSharedAxis(MaterialSharedAxis.X, false)
        reenterTransition = MaterialSharedAxis(MaterialSharedAxis.X, false)
        exitTransition = MaterialSharedAxis(MaterialSharedAxis.X, true)

        val playerIndex = getPlayerIndex()
        if (playerIndex != -1) {
            NativeInput.loadInputProfiles()
            NativeInput.reloadInputDevices()
        }
    }

    override fun onCreateView(
        inflater: LayoutInflater,
        container: ViewGroup?,
        savedInstanceState: Bundle?
    ): View {
        _binding = FragmentSettingsBinding.inflate(layoutInflater)
        return binding.root
    }

    @SuppressLint("NotifyDataSetChanged")
    override fun onViewCreated(view: View, savedInstanceState: Bundle?) {
        super.onViewCreated(view, savedInstanceState)
        settingsAdapter = SettingsAdapter(this, requireContext())
        presenter = SettingsFragmentPresenter(
            settingsViewModel,
            settingsAdapter!!,
            args.menuTag,
            activity
        )

        val toolbarTitle = resolveToolbarTitle()
        configureToolbar(toolbarTitle)

        val isLandscape = resources.configuration.orientation ==
            android.content.res.Configuration.ORIENTATION_LANDSCAPE ||
            resources.configuration.screenWidthDp >= 600
        binding.listSettings.apply {
            adapter = settingsAdapter
            layoutManager = if (isLandscape) {
                androidx.recyclerview.widget.GridLayoutManager(requireContext(), 2).apply {
                    spanSizeLookup = object : androidx.recyclerview.widget.GridLayoutManager.SpanSizeLookup() {
                        override fun getSpanSize(position: Int): Int {
                            val type = settingsAdapter?.getItemViewType(position)
                            return if (type == org.yuzu.yuzu_emu.features.settings.model.view.SettingsItem.TYPE_HEADER) 2 else 1
                        }
                    }
                }
            } else {
                LinearLayoutManager(requireContext())
            }
            itemAnimator = null
        }


        binding.editSettingsSearch.addTextChangedListener(object : android.text.TextWatcher {
            override fun beforeTextChanged(s: CharSequence?, start: Int, count: Int, after: Int) {}
            override fun onTextChanged(s: CharSequence?, start: Int, before: Int, count: Int) {
                val query = s?.toString() ?: ""
                binding.btnClearSearch.visibility = if (query.isNotEmpty()) View.VISIBLE else View.GONE
                presenter.filterSettings(query)
            }
            override fun afterTextChanged(s: android.text.Editable?) {}
        })

        binding.btnClearSearch.setOnClickListener {
            binding.editSettingsSearch.text?.clear()
        }

        binding.toolbarSettings.setNavigationOnClickListener {
            settingsViewModel.setShouldNavigateBack(true)
        }

        settingsViewModel.shouldReloadSettingsList.collect(
            viewLifecycleOwner,
            resetState = { settingsViewModel.setShouldReloadSettingsList(false) }
        ) { if (it) presenter.loadSettingsList() }
        settingsViewModel.adapterItemChanged.collect(
            viewLifecycleOwner,
            resetState = { settingsViewModel.setAdapterItemChanged(-1) }
        ) { if (it != -1) settingsAdapter?.notifyItemChanged(it) }
        settingsViewModel.datasetChanged.collect(
            viewLifecycleOwner,
            resetState = { settingsViewModel.setDatasetChanged(false) }
        ) { if (it) settingsAdapter?.notifyDataSetChanged() }
        settingsViewModel.reloadListAndNotifyDataset.collect(
            viewLifecycleOwner,
            resetState = { settingsViewModel.setReloadListAndNotifyDataset(false) }
        ) { if (it) presenter.loadSettingsList(true) }
        settingsViewModel.shouldShowResetInputDialog.collect(
            viewLifecycleOwner,
            resetState = { settingsViewModel.setShouldShowResetInputDialog(false) }
        ) {
            if (it) {
                MessageDialogFragment.newInstance(
                    activity = requireActivity(),
                    titleId = R.string.reset_mapping,
                    descriptionId = R.string.reset_mapping_description,
                    positiveAction = {
                        NativeInput.resetControllerMappings(getPlayerIndex())
                        settingsViewModel.setReloadListAndNotifyDataset(true)
                    },
                    negativeAction = {}
                ).show(parentFragmentManager, MessageDialogFragment.TAG)
            }
        }

        settingsViewModel.shouldShowPathPicker.collect(
            viewLifecycleOwner,
            resetState = { settingsViewModel.setShouldShowPathPicker(false) }
        ) {
            if (it) {
                handlePathPickerRequest()
            }
        }

        settingsViewModel.shouldShowPathResetDialog.collect(
            viewLifecycleOwner,
            resetState = { settingsViewModel.setShouldShowPathResetDialog(false) }
        ) {
            if (it) {
                showPathResetDialog()
            }
        }

        if (args.menuTag == Settings.MenuTag.SECTION_ROOT) {
            binding.toolbarSettings.inflateMenu(R.menu.menu_settings)
            binding.toolbarSettings.setOnMenuItemClickListener {
                when (it.itemId) {
                    R.id.action_search -> {
                        view.findNavController()
                            .navigate(R.id.action_settingsFragment_to_settingsSearchFragment)
                        true
                    }

                    R.id.action_reset -> {
                        settingsViewModel.setShouldShowResetSettingsDialog(true)
                        true
                    }

                    else -> false
                }
            }
        }

        presenter.onViewCreated()
        setInsets()
    }

    override fun onResume() {
        super.onResume()
        presenter.loadSettingsList()
    }

    private fun getPlayerIndex(): Int =
        when (args.menuTag) {
            Settings.MenuTag.SECTION_INPUT_PLAYER_ONE -> 0
            Settings.MenuTag.SECTION_INPUT_PLAYER_TWO -> 1
            Settings.MenuTag.SECTION_INPUT_PLAYER_THREE -> 2
            Settings.MenuTag.SECTION_INPUT_PLAYER_FOUR -> 3
            Settings.MenuTag.SECTION_INPUT_PLAYER_FIVE -> 4
            Settings.MenuTag.SECTION_INPUT_PLAYER_SIX -> 5
            Settings.MenuTag.SECTION_INPUT_PLAYER_SEVEN -> 6
            Settings.MenuTag.SECTION_INPUT_PLAYER_EIGHT -> 7
            else -> -1
        }

    private fun resolveToolbarTitle(): String {
        if (args.menuTag == Settings.MenuTag.SECTION_ROOT && args.game != null) {
            return args.game!!.title
        }
        return when (args.menuTag) {
            Settings.MenuTag.SECTION_INPUT_PLAYER_ONE -> Settings.getPlayerString(1)
            Settings.MenuTag.SECTION_INPUT_PLAYER_TWO -> Settings.getPlayerString(2)
            Settings.MenuTag.SECTION_INPUT_PLAYER_THREE -> Settings.getPlayerString(3)
            Settings.MenuTag.SECTION_INPUT_PLAYER_FOUR -> Settings.getPlayerString(4)
            Settings.MenuTag.SECTION_INPUT_PLAYER_FIVE -> Settings.getPlayerString(5)
            Settings.MenuTag.SECTION_INPUT_PLAYER_SIX -> Settings.getPlayerString(6)
            Settings.MenuTag.SECTION_INPUT_PLAYER_SEVEN -> Settings.getPlayerString(7)
            Settings.MenuTag.SECTION_INPUT_PLAYER_EIGHT -> Settings.getPlayerString(8)
            else -> getString(args.menuTag.titleId)
        }
    }

    private fun configureToolbar(title: String) {
        binding.toolbarSettings.title = title
    }

    private fun setInsets() {
        ViewCompat.setOnApplyWindowInsetsListener(
            binding.root
        ) { _: View, windowInsets: WindowInsetsCompat ->
            val barInsets = windowInsets.getInsets(WindowInsetsCompat.Type.systemBars())
            val cutoutInsets = windowInsets.getInsets(WindowInsetsCompat.Type.displayCutout())

            val leftInsets = barInsets.left + cutoutInsets.left
            val rightInsets = barInsets.right + cutoutInsets.right

            binding.listSettings.updateMargins(left = leftInsets, right = rightInsets)
            binding.listSettings.updatePadding(bottom = barInsets.bottom)

            binding.appbarSettings.updateMargins(left = leftInsets, right = rightInsets)
            windowInsets
        }
    }

    private fun hasAllFilesPermission(): Boolean {
        return if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            Environment.isExternalStorageManager()
        } else {
            true
        }
    }

    private fun requestAllFilesPermission() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            val intent = Intent(AndroidSettings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION)
            intent.data = "package:${requireContext().packageName}".toUri()
            requestAllFilesPermissionLauncher.launch(intent)
        }
    }

    private fun handlePathPickerRequest() {
        if (!hasAllFilesPermission()) {
            val builder = EdenMaterialDialog.builder(requireContext())
                .setTitle(R.string.all_files_permission_required)
                .setMessage(R.string.all_files_permission_required)
                .setPositiveButton(R.string.grant_permission) { _, _ ->
                    requestAllFilesPermission()
                }
                .setNegativeButton(R.string.cancel, null)
            showMaterialDialog(builder)
            return
        }
        showPathPickerDialog()
    }

    private fun showPathPickerDialog() {
        val pathSetting = settingsViewModel.clickedItem as? PathSetting
        val targetPath = if (pathSetting != null) {
            val cur = pathSetting.getCurrentPath()
            if (cur.isNotBlank() && PathUtil.validateDirectory(cur)) cur else pathSetting.getDefaultPath()
        } else {
            DirectoryInitialization.userDirectory ?: ""
        }
        val initialUri = if (targetPath.isNotBlank()) PathUtil.getInitialUriForPath(targetPath) else null
        org.yuzu.yuzu_emu.fragments.StormFolderPickerDialog.show(
            childFragmentManager,
            initialPath = targetPath.ifBlank { null },
            onSystemPickerRequested = { directoryPickerLauncher.launch(initialUri) }
        ) { pickedUri ->
            val rawPath = PathUtil.getPathFromUri(pickedUri)
            if (rawPath != null) {
                pathSetting?.let { handleSelectedPath(it, rawPath) }
            }
        }
    }

    private val directoryPickerLauncher = registerForActivityResult(
        ActivityResultContracts.OpenDocumentTree()
    ) { uri ->
        if (uri != null) {
            val pathSetting = settingsViewModel.clickedItem as? PathSetting ?: return@registerForActivityResult
            val rawPath = PathUtil.getPathFromUri(uri)
            if (rawPath != null) {
                pathSetting?.let { handleSelectedPath(it, rawPath) }
            } else {
                Toast.makeText(
                    requireContext(),
                    R.string.invalid_directory,
                    Toast.LENGTH_SHORT
                ).show()
            }
        }
    }

    private fun handleSelectedPath(pathSetting: PathSetting, path: String) {
        if (!PathUtil.validateDirectory(path)) {
            Toast.makeText(
                requireContext(),
                R.string.invalid_directory,
                Toast.LENGTH_SHORT
            ).show()
            return
        }

        if (pathSetting.pathType == PathSetting.PathType.SAVE_DATA) {
            val oldPath = pathSetting.getCurrentPath()
            if (oldPath != path) {
                promptSaveMigration(pathSetting, oldPath, path)
            }
        } else if (pathSetting.pathType == PathSetting.PathType.NAND) {
            val oldPath = pathSetting.getCurrentPath()
            if (oldPath != path) {
                promptNandMigration(pathSetting, oldPath, path)
            }
        } else {
            setPathAndNotify(pathSetting, path)
        }
    }

    private fun promptNandMigration(pathSetting: PathSetting, fromPath: String, toPath: String) {
        if (NativeLibrary.isRunning()) {
            Toast.makeText(
                requireContext(),
                R.string.nand_migration_game_running,
                Toast.LENGTH_SHORT
            ).show()
            return
        }
        if (PathUtil.isSameOrInside(fromPath, toPath) || PathUtil.isSameOrInside(toPath, fromPath)) {
            Toast.makeText(
                requireContext(),
                R.string.invalid_directory,
                Toast.LENGTH_SHORT
            ).show()
            return
        }
        if (PathUtil.NAND_CONTENT_FOLDERS.none { PathUtil.hasContent("$fromPath/$it") }) {
            setPathAndNotify(pathSetting, toPath)
            return
        }

        val destinationHasContent =
            PathUtil.NAND_CONTENT_FOLDERS.any { PathUtil.hasContent("$toPath/$it") }
        val builder = EdenMaterialDialog.builder(requireContext())
            .setTitle(R.string.nand_migration)
            .setMessage(
                if (destinationHasContent) {
                    R.string.nand_migration_replace_question
                } else {
                    R.string.nand_migration_question
                }
            )
            .setPositiveButton(R.string.confirm) { _, _ ->
                val activity = requireActivity()
                ProgressDialogFragment.newInstance(
                    activity,
                    R.string.nand_migration_copying,
                    true
                ) { progressCallback, _ ->
                    moveNandContent(activity, pathSetting, fromPath, toPath, progressCallback)
                }.show(parentFragmentManager, ProgressDialogFragment.TAG)
            }
            .setNegativeButton(R.string.skip_migration) { _, _ ->
                setPathAndNotify(pathSetting, toPath)
            }
            .setNeutralButton(R.string.cancel, null)
        showMaterialDialog(builder)
    }

    private fun moveNandContent(
        activity: androidx.fragment.app.FragmentActivity,
        pathSetting: PathSetting,
        fromPath: String,
        toPath: String,
        progressCallback: (max: Long, progress: Long) -> Boolean
    ): Any {
        val source = File(fromPath)
        val needed = PathUtil.NAND_CONTENT_FOLDERS.sumOf {
            PathUtil.directorySize(File(source, it))
        }
        val available = File(toPath).usableSpace
        if (needed > available) {
            return activity.getString(
                R.string.nand_migration_no_space,
                android.text.format.Formatter.formatFileSize(activity, needed),
                android.text.format.Formatter.formatFileSize(activity, available)
            )
        }

        val result = PathUtil.copyFolders(source, File(toPath), PathUtil.NAND_CONTENT_FOLDERS) {
            progressCallback(needed, it)
        }
        when (result) {
            PathUtil.CopyResult.CANCELLED -> return Unit
            PathUtil.CopyResult.FAILED -> return MessageDialogFragment.newInstance(
                activity,
                titleId = R.string.nand_migration,
                descriptionId = R.string.nand_migration_failed
            )
            PathUtil.CopyResult.COPIED -> Unit
        }

        val savesInNand = NativeConfig.getSaveDir() == fromPath
        pathSetting.setPath(toPath)
        if (savesInNand) {
            NativeConfig.setSaveDir(toPath)
        }
        try {
            NativeConfig.saveGlobalConfig()
            NativeConfig.reloadGlobalConfig()
        } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[SettingsFragment] ${err.message ?: "error"}")
        }
        GameHelper.reinitializeSystem()
        activity.runOnUiThread {
            if (isAdded) {
                val position = settingsViewModel.pathSettingPosition.value
                if (position >= 0) {
                    settingsAdapter?.notifyItemChanged(position)
                }
            }
            val freedStr = android.text.format.Formatter.formatFileSize(activity, needed)
            val cleanupBuilder = EdenMaterialDialog.builder(activity)
                .setTitle(R.string.nand_migration_free_space)
                .setMessage(activity.getString(R.string.nand_migration_free_space_question, freedStr))
                .setPositiveButton(R.string.delete) { _, _ ->
                    Thread {
                        PathUtil.NAND_CONTENT_FOLDERS.forEach { folder ->
                            File(source, folder).deleteRecursively()
                        }
                    }.start()
                }
                .setNegativeButton(R.string.nand_migration_keep, null)
            showMaterialDialog(cleanupBuilder)
        }
        return activity.getString(R.string.nand_migration_done)
    }

    private fun promptSaveMigration(pathSetting: PathSetting, fromPath: String, toPath: String) {
        val sourceSavePath = "$fromPath/user/save"
        val destSavePath = "$toPath/user/save"
        val sourceSaveDir = File(sourceSavePath)
        val destSaveDir = File(destSavePath)

        val sourceHasSaves = PathUtil.hasContent(sourceSavePath)
        val destHasSaves = PathUtil.hasContent(destSavePath)

        if (!sourceHasSaves) {
            setPathAndNotify(pathSetting, toPath)
            return
        }

        if (destHasSaves) {
            val builder = EdenMaterialDialog.builder(requireContext())
                .setTitle(R.string.migrate_save_data)
                .setMessage(R.string.destination_has_saves)
                .setPositiveButton(R.string.confirm) { _, _ ->
                    migrateSaveData(pathSetting, sourceSaveDir, destSaveDir, toPath)
                }
                .setNegativeButton(R.string.skip_migration) { _, _ ->
                    setPathAndNotify(pathSetting, toPath)
                }
                .setNeutralButton(R.string.cancel, null)
            showMaterialDialog(builder)
        } else {
            val builder = EdenMaterialDialog.builder(requireContext())
                .setTitle(R.string.migrate_save_data)
                .setMessage(R.string.migrate_save_data_question)
                .setPositiveButton(R.string.confirm) { _, _ ->
                    migrateSaveData(pathSetting, sourceSaveDir, destSaveDir, toPath)
                }
                .setNegativeButton(R.string.skip_migration) { _, _ ->
                    setPathAndNotify(pathSetting, toPath)
                }
                .setNeutralButton(R.string.cancel, null)
            showMaterialDialog(builder)
        }
    }

    private fun migrateSaveData(
        pathSetting: PathSetting,
        sourceDir: File,
        destDir: File,
        newPath: String
    ) {
        Thread {
            val success = PathUtil.copyDirectory(sourceDir, destDir, overwrite = true)

            activity?.runOnUiThread {
                if (!isAdded) return@runOnUiThread
                if (success) {
                    setPathAndNotify(pathSetting, newPath)
                    Toast.makeText(
                        requireContext(),
                        R.string.save_migration_complete,
                        Toast.LENGTH_SHORT
                    ).show()
                } else {
                    Toast.makeText(
                        requireContext(),
                        R.string.save_migration_failed,
                        Toast.LENGTH_SHORT
                    ).show()
                }
            }
        }.start()
    }

    private fun setPathAndNotify(pathSetting: PathSetting, path: String) {
        if (!isAdded) return
        pathSetting.setPath(path)
        try {
            NativeConfig.saveGlobalConfig()
            NativeConfig.reloadGlobalConfig()
        } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[SettingsFragment] ${err.message ?: "error"}")
        }

        if (pathSetting.pathType == PathSetting.PathType.NAND) {
            Thread { GameHelper.reinitializeSystem() }.start()
        }

        val messageResId = if (pathSetting.pathType == PathSetting.PathType.SAVE_DATA) {
            R.string.save_directory_set
        } else {
            R.string.path_set
        }

        context?.let { ctx ->
            Toast.makeText(
                ctx,
                messageResId,
                Toast.LENGTH_SHORT
            ).show()
        }

        val position = settingsViewModel.pathSettingPosition.value
        if (position >= 0) {
            settingsAdapter?.notifyItemChanged(position)
        }
    }

    private fun showPathResetDialog() {
        val pathSetting = settingsViewModel.clickedItem as? PathSetting ?: return

        if (pathSetting.isUsingDefaultPath()) {
            return
        }

        val currentPath = pathSetting.getCurrentPath()
        val defaultPath = pathSetting.getDefaultPath()

        if (pathSetting.pathType == PathSetting.PathType.NAND) {
            val builder = EdenMaterialDialog.builder(requireContext())
                .setTitle(R.string.reset_to_default)
                .setMessage(defaultPath)
                .setPositiveButton(R.string.confirm) { _, _ ->
                    handleSelectedPath(pathSetting, defaultPath)
                }
                .setNegativeButton(R.string.cancel, null)
            showMaterialDialog(builder)
            return
        }

        if (pathSetting.pathType == PathSetting.PathType.SDMC) {
            val builder = EdenMaterialDialog.builder(requireContext())
                .setTitle(R.string.reset_to_default)
                .setMessage(defaultPath)
                .setPositiveButton(R.string.confirm) { _, _ ->
                    setPathAndNotify(pathSetting, defaultPath)
                }
                .setNegativeButton(R.string.cancel, null)
            showMaterialDialog(builder)
            return
        }

        val sourceSaveDir = File(currentPath, "user/save")
        val destSaveDir = File(defaultPath, "user/save")
        val isSameDir = try {
            sourceSaveDir.canonicalPath.equals(destSaveDir.canonicalPath, ignoreCase = true)
        } catch (_: Exception) {
            false
        }

        if (isSameDir || !sourceSaveDir.exists() || sourceSaveDir.listFiles()?.isNotEmpty() != true) {
            val builder = EdenMaterialDialog.builder(requireContext())
                .setTitle(R.string.reset_to_default)
                .setMessage(defaultPath)
                .setPositiveButton(R.string.confirm) { _, _ ->
                    setPathAndNotify(pathSetting, defaultPath)
                }
                .setNegativeButton(R.string.cancel, null)
            showMaterialDialog(builder)
            return
        }

        val builder = EdenMaterialDialog.builder(requireContext())
            .setTitle(R.string.reset_to_default)
            .setMessage(R.string.migrate_save_data_question)
            .setPositiveButton(R.string.confirm) { _, _ ->
                migrateSaveData(pathSetting, sourceSaveDir, destSaveDir, defaultPath)
            }
            .setNegativeButton(R.string.skip_migration) { _, _ ->
                setPathAndNotify(pathSetting, defaultPath)
            }
            .setNeutralButton(R.string.cancel, null)
        showMaterialDialog(builder)
    }

    private fun showMaterialDialog(builder: MaterialAlertDialogBuilder) {
        val dialog = builder.create()
        dialog.setOnShowListener {
            dialog.window?.let { window ->
                ThemeHelper.applySystemBarsTheme(window, requireContext())
            }
        }
        dialog.setOnDismissListener {
            activity?.window?.let { window ->
                ThemeHelper.applySystemBarsTheme(window, requireContext())
            }
        }
        dialog.show()
    }
}
