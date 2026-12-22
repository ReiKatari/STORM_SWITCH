// SPDX-FileCopyrightText: 2023 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

package org.yuzu.yuzu_emu.fragments

import android.view.KeyEvent

import android.app.Dialog
import android.content.DialogInterface
import android.os.Bundle
import androidx.fragment.app.DialogFragment
import androidx.navigation.fragment.findNavController
import com.google.android.material.dialog.MaterialAlertDialogBuilder
import org.yuzu.yuzu_emu.utils.EdenMaterialDialog
import org.yuzu.yuzu_emu.HomeNavigationDirections
import org.yuzu.yuzu_emu.R
import org.yuzu.yuzu_emu.model.Game
import org.yuzu.yuzu_emu.utils.SerializableHelper.parcelable

class LaunchGameDialogFragment : DialogFragment() {
    private var selectedItem = 1

    override fun onCreateDialog(savedInstanceState: Bundle?): Dialog {
        val game = requireArguments().parcelable<Game>(GAME)
        val launchOptions = arrayOf(getString(R.string.global), getString(R.string.custom))

        if (savedInstanceState != null) {
            selectedItem = savedInstanceState.getInt(SELECTED_ITEM)
        }

        return EdenMaterialDialog.builder(requireContext())
            .setTitle(R.string.launch_options)
            .setPositiveButton(android.R.string.ok) { _: DialogInterface, _: Int ->
                try {
                    val action = HomeNavigationDirections
                        .actionGlobalEmulationActivity(game, selectedItem != 0)
                    requireParentFragment().findNavController().navigate(action)
                } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[LaunchGameDialogFragment] ${err.message ?: "error"}")
                    try {
                        game?.launchIntent?.let { requireContext().startActivity(it) }
                    } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[LaunchGameDialogFragment] ${err.message ?: "error"}") }
                }
            }
            .setSingleChoiceItems(launchOptions, 1) { _: DialogInterface, i: Int ->
                selectedItem = i
            }
            .setNegativeButton(android.R.string.cancel, null)
            .show()
    }

    override fun onSaveInstanceState(outState: Bundle) {
        super.onSaveInstanceState(outState)
        outState.putInt(SELECTED_ITEM, selectedItem)
    }

    override fun onStart() {
        super.onStart()
        dialog?.setOnKeyListener { _, keyCode, event ->
            if (keyCode == KeyEvent.KEYCODE_ESCAPE && event.action == KeyEvent.ACTION_UP) {
                dismissAllowingStateLoss()
                true
            } else {
                false
            }
        }
    }

    companion object {
        const val TAG = "LaunchGameDialogFragment"

        const val GAME = "Game"
        const val SELECTED_ITEM = "SelectedItem"

        fun newInstance(game: Game): LaunchGameDialogFragment {
            val args = Bundle()
            args.putParcelable(GAME, game)
            val fragment = LaunchGameDialogFragment()
            fragment.arguments = args
            return fragment
        }
    }
}
