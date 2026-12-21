// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.features.fetcher

import android.view.LayoutInflater
import android.view.ViewGroup
import androidx.core.view.isVisible
import androidx.fragment.app.FragmentActivity
import androidx.lifecycle.LifecycleOwner
import androidx.recyclerview.widget.DiffUtil
import androidx.recyclerview.widget.LinearLayoutManager
import androidx.recyclerview.widget.RecyclerView
import androidx.transition.ChangeBounds
import androidx.transition.Fade
import androidx.transition.TransitionManager
import androidx.transition.TransitionSet
import org.yuzu.yuzu_emu.databinding.ItemDriverGroupBinding
import org.yuzu.yuzu_emu.model.DriverViewModel
import org.yuzu.yuzu_emu.utils.DriverRepositoryCatalog.DriverGroup
import java.time.format.DateTimeFormatter
import java.util.Locale

class DriverGroupAdapter(
    private val activity: FragmentActivity,
    private val lifecycleOwner: LifecycleOwner,
    private val driverViewModel: DriverViewModel
) : RecyclerView.Adapter<DriverGroupAdapter.DriverGroupViewHolder>() {
    private var driverGroups: List<DriverGroup> = emptyList()
    private val expandedRepos = mutableSetOf<String>()

    companion object {
        private val dateFormatter: DateTimeFormatter =
            DateTimeFormatter.ofPattern("dd.MM.yyyy", Locale.US)
    }

    inner class DriverGroupViewHolder(
        private val binding: ItemDriverGroupBinding
    ) : RecyclerView.ViewHolder(binding.root) {
        private var boundRepoPath: String? = null

        fun bind(group: DriverGroup) {
            boundRepoPath = group.repoPath
            binding.textGroupName.text = group.name
            binding.textReleaseCount.text = group.releases.size.toString()

            val latestDate = group.latestPublishTime?.format(dateFormatter)
            binding.textLatestDate.isVisible = !latestDate.isNullOrEmpty()
            binding.textLatestDate.text = latestDate.orEmpty()

            if (binding.recyclerReleases.layoutManager == null) {
                binding.recyclerReleases.layoutManager = LinearLayoutManager(activity)
                binding.recyclerReleases.addItemDecoration(
                    SpacingItemDecoration(
                        (activity.resources.displayMetrics.density * 8).toInt()
                    )
                )
            }

            val isExpanded = expandedRepos.contains(group.repoPath)
            applyExpandedState(group, isExpanded, animate = false)

            binding.headerGroup.setOnClickListener {
                val nowExpanded = if (expandedRepos.contains(group.repoPath)) {
                    expandedRepos.remove(group.repoPath)
                    false
                } else {
                    expandedRepos.add(group.repoPath)
                    true
                }
                applyExpandedState(group, nowExpanded, animate = true)
            }
        }

        private fun applyExpandedState(
            group: DriverGroup,
            expanded: Boolean,
            animate: Boolean
        ) {
            if (animate) {
                TransitionManager.beginDelayedTransition(
                    binding.root,
                    TransitionSet().addTransition(Fade()).addTransition(ChangeBounds())
                        .setDuration(200)
                )
            }

            binding.imageDropdownArrow.rotation = if (expanded) 180f else 0f
            binding.recyclerReleases.isVisible = expanded
            if (expanded) {
                binding.recyclerReleases.adapter = ReleaseAdapter(
                    group.releases,
                    activity,
                    lifecycleOwner,
                    driverViewModel
                )
            } else {
                binding.recyclerReleases.adapter = null
            }
        }

        fun clear() {
            boundRepoPath = null
            binding.headerGroup.setOnClickListener(null)
            binding.recyclerReleases.adapter = null
            binding.recyclerReleases.isVisible = false
            binding.imageDropdownArrow.rotation = 0f
        }
    }

    override fun onCreateViewHolder(parent: ViewGroup, viewType: Int): DriverGroupViewHolder {
        val binding = ItemDriverGroupBinding.inflate(
            LayoutInflater.from(parent.context),
            parent,
            false
        )
        return DriverGroupViewHolder(binding)
    }

    override fun onBindViewHolder(holder: DriverGroupViewHolder, position: Int) {
        holder.bind(driverGroups[position])
    }

    override fun onViewRecycled(holder: DriverGroupViewHolder) {
        super.onViewRecycled(holder)
        holder.clear()
    }

    override fun getItemCount(): Int = driverGroups.size

    fun updateDriverGroups(newDriverGroups: List<DriverGroup>) {
        val oldList = driverGroups
        val diff = DiffUtil.calculateDiff(object : DiffUtil.Callback() {
            override fun getOldListSize(): Int = oldList.size
            override fun getNewListSize(): Int = newDriverGroups.size

            override fun areItemsTheSame(oldItemPosition: Int, newItemPosition: Int): Boolean =
                oldList[oldItemPosition].repoPath == newDriverGroups[newItemPosition].repoPath

            override fun areContentsTheSame(oldItemPosition: Int, newItemPosition: Int): Boolean =
                oldList[oldItemPosition] == newDriverGroups[newItemPosition]
        })
        driverGroups = newDriverGroups
        diff.dispatchUpdatesTo(this)
    }

    fun notifyInstalledStateChanged() {
        for (i in driverGroups.indices) {
            if (expandedRepos.contains(driverGroups[i].repoPath)) {
                notifyItemChanged(i)
            }
        }
    }
}
