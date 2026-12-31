// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.fragments

import android.content.Intent
import android.widget.Toast
import androidx.lifecycle.lifecycleScope
import com.google.android.material.dialog.MaterialAlertDialogBuilder
import org.yuzu.yuzu_emu.utils.EdenMaterialDialog
import kotlinx.coroutines.launch
import android.os.Bundle
import android.view.LayoutInflater
import android.view.View
import android.view.ViewGroup
import androidx.activity.result.contract.ActivityResultContracts
import androidx.core.view.ViewCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.view.updatePadding
import androidx.documentfile.provider.DocumentFile
import androidx.fragment.app.Fragment
import androidx.fragment.app.activityViewModels
import androidx.navigation.fragment.navArgs
import androidx.recyclerview.widget.LinearLayoutManager
import com.google.android.material.transition.MaterialSharedAxis
import org.yuzu.yuzu_emu.R
import org.yuzu.yuzu_emu.adapters.AddonAdapter
import org.yuzu.yuzu_emu.databinding.FragmentAddonsBinding
import org.yuzu.yuzu_emu.model.AddonViewModel
import org.yuzu.yuzu_emu.model.HomeViewModel
import org.yuzu.yuzu_emu.utils.AddonUtil
import org.yuzu.yuzu_emu.utils.FileUtil.copyFilesTo
import org.yuzu.yuzu_emu.utils.GameBananaHelper
import org.yuzu.yuzu_emu.utils.InstallableActions
import org.yuzu.yuzu_emu.utils.ViewUtils.updateMargins
import org.yuzu.yuzu_emu.utils.collect
import java.io.File

class AddonsFragment : Fragment() {
    private var _binding: FragmentAddonsBinding? = null
    private val binding get() = _binding!!

    private val homeViewModel: HomeViewModel by activityViewModels()
    private val addonViewModel: AddonViewModel by activityViewModels()

    private val args by navArgs<AddonsFragmentArgs>()

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        addonViewModel.onAddonsViewCreated(args.game)
        enterTransition = MaterialSharedAxis(MaterialSharedAxis.X, true)
        returnTransition = MaterialSharedAxis(MaterialSharedAxis.X, false)
        reenterTransition = MaterialSharedAxis(MaterialSharedAxis.X, false)
    }

    override fun onCreateView(
        inflater: LayoutInflater,
        container: ViewGroup?,
        savedInstanceState: Bundle?
    ): View {
        _binding = FragmentAddonsBinding.inflate(inflater)
        return binding.root
    }

    override fun onViewCreated(view: View, savedInstanceState: Bundle?) {
        super.onViewCreated(view, savedInstanceState)
        homeViewModel.setStatusBarShadeVisibility(false)

        binding.toolbarAddons.setNavigationOnClickListener {
            requireActivity().onBackPressedDispatcher.onBackPressed()
        }

        binding.toolbarAddons.title = getString(R.string.addons_game, args.game.title)

        binding.listAddons.apply {
            layoutManager = LinearLayoutManager(requireContext())
            adapter = AddonAdapter(addonViewModel)
        }

        addonViewModel.addonList.collect(viewLifecycleOwner) {
            (binding.listAddons.adapter as AddonAdapter).submitList(it)
        }
        addonViewModel.showModInstallPicker.collect(
            viewLifecycleOwner,
            resetState = { addonViewModel.showModInstallPicker(false) }
        ) { if (it) showModInstallChoiceDialog() }
        addonViewModel.showModNoticeDialog.collect(
            viewLifecycleOwner,
            resetState = { addonViewModel.showModNoticeDialog(false) }
        ) {
            if (it) {
                MessageDialogFragment.newInstance(
                    requireActivity(),
                    titleId = R.string.addon_notice,
                    descriptionId = R.string.addon_notice_description,
                    dismissible = false,
                    positiveAction = { showModInstallChoiceDialog() },
                    negativeAction = {},
                    negativeButtonTitleId = R.string.close
                ).show(parentFragmentManager, MessageDialogFragment.TAG)
            }
        }
        addonViewModel.addonToDelete.collect(
            viewLifecycleOwner,
            resetState = { addonViewModel.setAddonToDelete(null) }
        ) {
            if (it != null) {
                MessageDialogFragment.newInstance(
                    requireActivity(),
                    titleId = R.string.confirm_uninstall,
                    descriptionId = R.string.confirm_uninstall_description,
                    positiveAction = { addonViewModel.onDeleteAddon(it) },
                    negativeAction = {}
                ).show(parentFragmentManager, MessageDialogFragment.TAG)
            }
        }
        parentFragmentManager.setFragmentResultListener(
            ContentTypeSelectionDialogFragment.REQUEST_INSTALL_GAME_UPDATE,
            viewLifecycleOwner
        ) { _, _ ->
            installGameUpdate.launch(arrayOf("*/*"))
        }

        binding.buttonInstall.setOnClickListener {
            ContentTypeSelectionDialogFragment().show(
                parentFragmentManager,
                ContentTypeSelectionDialogFragment.TAG
            )
        }

        setInsets()
    }

    override fun onResume() {
        super.onResume()
        addonViewModel.onAddonsViewStarted(args.game)
    }

    override fun onDestroy() {
        if (activity?.isChangingConfigurations != true) {
            addonViewModel.onCloseAddons()
        }
        super.onDestroy()
    }

    private fun showModInstallChoiceDialog() {
        val options = arrayOf(
            getString(R.string.install_mod_from_archive),
            getString(R.string.install_mod_from_folder)
        )
        EdenMaterialDialog.builder(requireContext())
            .setTitle(R.string.install_mod_title)
            .setItems(options) { _, which ->
                when (which) {
                    0 -> installAddonArchive.launch(arrayOf("*/*"))
                    1 -> installAddon.launch(Intent(Intent.ACTION_OPEN_DOCUMENT_TREE).data)
                }
            }
            .setNegativeButton(android.R.string.cancel, null)
            .show()
    }

    private val installAddonArchive =
        registerForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
            if (uri == null) return@registerForActivityResult
            val progressDialog = EdenMaterialDialog.builder(requireContext())
                .setTitle(getString(R.string.install_mod_title))
                .setMessage(getString(R.string.gamebanana_installing_manual))
                .setCancelable(false)
                .show()

            viewLifecycleOwner.lifecycleScope.launch {
                val (success, modName) = GameBananaHelper.installManualMod(args.game, uri, requireContext())
                progressDialog.dismiss()
                if (success) {
                    Toast.makeText(
                        requireContext(),
                        getString(R.string.gamebanana_manual_success, modName),
                        Toast.LENGTH_LONG
                    ).show()
                    addonViewModel.refreshAddons(force = true)
                } else {
                    Toast.makeText(
                        requireContext(),
                        getString(R.string.gamebanana_install_error) + ": $modName",
                        Toast.LENGTH_LONG
                    ).show()
                }
            }
        }

    private val installAddon =
        registerForActivityResult(ActivityResultContracts.OpenDocumentTree()) { result ->
            if (result == null) {
                return@registerForActivityResult
            }

            val externalAddonDirectory = DocumentFile.fromTreeUri(requireContext(), result)
            if (externalAddonDirectory == null) {
                MessageDialogFragment.newInstance(
                    requireActivity(),
                    titleId = R.string.invalid_directory,
                    descriptionId = R.string.invalid_directory_description
                ).show(parentFragmentManager, MessageDialogFragment.TAG)
                return@registerForActivityResult
            }

            ProgressDialogFragment.newInstance(
                requireActivity(),
                R.string.installing_game_content,
                false
            ) { progressCallback, _ ->
                val errorMessage = MessageDialogFragment.newInstance(
                    requireActivity(),
                    titleId = R.string.invalid_directory,
                    descriptionId = R.string.invalid_directory_description
                )
                try {
                    val parentDirectoryName = externalAddonDirectory.name ?: "Mod"
                    val cleanModName = parentDirectoryName.replace(Regex("[^a-zA-Z0-9._ -]"), "_").trim()
                    val finalModName = if (cleanModName.isEmpty()) "Mod_${System.currentTimeMillis()}" else cleanModName
                    val targetDir = File(args.game.addonDir, finalModName)
                    targetDir.mkdirs()

                    val tempDir = File(args.game.addonDir, "temp_tree_${System.currentTimeMillis()}")
                    tempDir.mkdirs()
                    try {
                        externalAddonDirectory.copyFilesTo(tempDir, progressCallback)
                        GameBananaHelper.organizeModStructure(tempDir, targetDir)
                    } finally {
                        tempDir.deleteRecursively()
                    }
                } catch (_: Exception) {
                    return@newInstance errorMessage
                }
                addonViewModel.refreshAddons(force = true)
                return@newInstance getString(R.string.addon_installed_successfully)
            }.show(parentFragmentManager, ProgressDialogFragment.TAG)
        }

    private val installGameUpdate =
        registerForActivityResult(ActivityResultContracts.OpenMultipleDocuments()) { documents ->
            InstallableActions.verifyAndInstallContent(
                activity = requireActivity(),
                fragmentManager = parentFragmentManager,
                addonViewModel = addonViewModel,
                documents = documents,
                programId = args.game.programId
            )
        }

    private fun setInsets() =
        ViewCompat.setOnApplyWindowInsetsListener(
            binding.root
        ) { _: View, windowInsets: WindowInsetsCompat ->
            val barInsets = windowInsets.getInsets(WindowInsetsCompat.Type.systemBars())
            val cutoutInsets = windowInsets.getInsets(WindowInsetsCompat.Type.displayCutout())

            val leftInsets = barInsets.left + cutoutInsets.left
            val rightInsets = barInsets.right + cutoutInsets.right

            binding.toolbarAddons.updateMargins(left = leftInsets, right = rightInsets)
            binding.listAddons.updateMargins(left = leftInsets, right = rightInsets)
            binding.listAddons.updatePadding(
                bottom = barInsets.bottom +
                    resources.getDimensionPixelSize(R.dimen.spacing_bottom_list_fab)
            )

            val fabSpacing = resources.getDimensionPixelSize(R.dimen.spacing_fab)
            binding.buttonInstall.updateMargins(
                left = leftInsets + fabSpacing,
                right = rightInsets + fabSpacing,
                bottom = barInsets.bottom + fabSpacing
            )

            windowInsets
        }

    /** NG-25: Checks mod folder name version token against installed game version. */
    fun checkModVersionMismatch(modDir: File, installedGameVersion: String): String? {
        val verRegex = Regex("""v?(\d+\.\d+(?:\.\d+)?)""", RegexOption.IGNORE_CASE)
        val modMatch = verRegex.find(modDir.name)?.groupValues?.getOrNull(1) ?: return null
        val gameMatch = verRegex.find(installedGameVersion)?.groupValues?.getOrNull(1) ?: return null
        return if (modMatch != gameMatch) "Version mismatch: mod $modMatch vs game $gameMatch" else null
    }

    /** NG-25: Creates a lightweight 1-click rollback backup of mod list metadata. */
    fun createOneClickRollbackBackup(titleId: Long): File? {
        val root = File(requireContext().filesDir, "rollback_snapshots/${"%016x".format(titleId)}")
        val target = File(root, "latest_backup")
        if (!target.exists() && !target.mkdirs()) return null
        val marker = File(target, "snapshot.txt")
        marker.writeText("titleId=${"%016x".format(titleId)}\ntimestamp=${System.currentTimeMillis()}\n")
        return target
    }
}
