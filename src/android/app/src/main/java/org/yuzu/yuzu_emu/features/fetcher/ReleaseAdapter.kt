// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.features.fetcher

import android.animation.LayoutTransition
import android.content.res.ColorStateList
import android.text.Html
import android.text.Html.FROM_HTML_MODE_COMPACT
import android.text.TextUtils
import android.view.LayoutInflater
import android.view.ViewGroup
import android.widget.Toast
import androidx.core.net.toUri
import androidx.core.view.isVisible
import androidx.fragment.app.FragmentActivity
import androidx.lifecycle.LifecycleOwner
import androidx.lifecycle.lifecycleScope
import androidx.recyclerview.widget.RecyclerView
import androidx.transition.ChangeBounds
import androidx.transition.Fade
import androidx.transition.TransitionManager
import androidx.transition.TransitionSet
import com.google.android.material.button.MaterialButton
import com.google.android.material.color.MaterialColors
import com.google.android.material.dialog.MaterialAlertDialogBuilder
import org.yuzu.yuzu_emu.utils.EdenMaterialDialog
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import okhttp3.Request
import org.commonmark.parser.Parser
import org.commonmark.renderer.html.HtmlRenderer
import org.yuzu.yuzu_emu.R
import org.yuzu.yuzu_emu.databinding.DialogProgressBinding
import org.yuzu.yuzu_emu.databinding.ItemReleaseBinding
import org.yuzu.yuzu_emu.features.settings.model.StringSetting
import org.yuzu.yuzu_emu.model.DriverViewModel
import org.yuzu.yuzu_emu.utils.DriverRepositoryCatalog.Release
import org.yuzu.yuzu_emu.utils.FileUtil
import org.yuzu.yuzu_emu.utils.GpuDriverHelper
import org.yuzu.yuzu_emu.utils.NativeConfig
import org.yuzu.yuzu_emu.utils.StormNetwork
import java.io.File
import java.io.FileOutputStream
import java.io.IOException
import java.time.format.DateTimeFormatter
import java.util.Locale

class ReleaseAdapter(
    private val releases: List<Release>,
    private val activity: FragmentActivity,
    private val lifecycleOwner: LifecycleOwner,
    private val driverViewModel: DriverViewModel
) : RecyclerView.Adapter<ReleaseAdapter.ReleaseViewHolder>() {
    private val expandedBodies = mutableSetOf<String>()
    private val expandedDownloads = mutableSetOf<String>()

    companion object {
        private val markdownParser: Parser by lazy { Parser.builder().build() }
        private val htmlRenderer: HtmlRenderer by lazy { HtmlRenderer.builder().build() }
        private val dateFormatter: DateTimeFormatter =
            DateTimeFormatter.ofPattern("dd.MM.yyyy", Locale.US)
    }

    private fun isActivityAlive(): Boolean = !activity.isFinishing && !activity.isDestroyed

    inner class ReleaseViewHolder(
        private val binding: ItemReleaseBinding
    ) : RecyclerView.ViewHolder(binding.root) {
        init {
            binding.root.let { root ->
                val layoutTransition = root.layoutTransition ?: LayoutTransition().apply {
                    enableTransitionType(LayoutTransition.CHANGING)
                    setDuration(125)
                }
                root.layoutTransition = layoutTransition
            }

            (binding.textBody.parent as? ViewGroup)?.isTransitionGroup = false
            binding.containerDownloads.isTransitionGroup = false
        }

        private fun renderBody(release: Release, bodyPreview: String, expanded: Boolean) {
            if (!expanded) {
                val previewHtml = bodyPreview
                    .replace("\\r\\n", "\n")
                    .replace("\\n", "\n")
                    .replace("\n", "<br>")
                binding.textBody.text = Html.fromHtml(previewHtml, FROM_HTML_MODE_COMPACT)
                binding.textBody.maxLines = 3
                binding.textBody.ellipsize = TextUtils.TruncateAt.END
            } else {
                val fullBody = release.body
                    .replace("\\r\\n", "\n\n")
                    .replace("\\n", "\n\n")
                try {
                    val doc = markdownParser.parse(fullBody)
                    val html = htmlRenderer.render(doc)
                    binding.textBody.text = Html.fromHtml(html, FROM_HTML_MODE_COMPACT)
                } catch (_: Exception) {
                    binding.textBody.text = fullBody
                }
                binding.textBody.maxLines = Integer.MAX_VALUE
                binding.textBody.ellipsize = null
            }
        }

        private fun applyDownloadsState(expanded: Boolean) {
            binding.containerDownloads.isVisible = expanded
            binding.imageDownloadsArrow.rotation = if (expanded) 180f else 0f
            binding.buttonToggleDownloads.text = if (expanded) {
                activity.getString(R.string.hide_downloads)
            } else {
                activity.getString(R.string.show_downloads)
            }
        }

        fun bind(release: Release) {
            val releaseKey = "${release.tagName}|${release.title}"
            binding.textReleaseName.text = release.title
            binding.badgeLatest.isVisible = release.latest
            binding.textReleaseDate.text = release.publishTime.format(dateFormatter)

            val bodyPreview = release.body.take(150).replace("#", "").removeSurrounding(" ")
            renderBody(release, bodyPreview, expanded = expandedBodies.contains(releaseKey))

            binding.textBody.setOnClickListener {
                TransitionManager.beginDelayedTransition(
                    binding.root,
                    TransitionSet().addTransition(Fade()).addTransition(ChangeBounds())
                        .setDuration(100)
                )
                val nowExpanded = if (expandedBodies.contains(releaseKey)) {
                    expandedBodies.remove(releaseKey)
                    false
                } else {
                    expandedBodies.add(releaseKey)
                    true
                }
                renderBody(release, bodyPreview, expanded = nowExpanded)
            }

            applyDownloadsState(expanded = expandedDownloads.contains(releaseKey))

            val onDownloadsClick = {
                TransitionManager.beginDelayedTransition(
                    binding.root,
                    TransitionSet().addTransition(Fade()).addTransition(ChangeBounds())
                        .setDuration(100)
                )
                val nowExpanded = if (expandedDownloads.contains(releaseKey)) {
                    expandedDownloads.remove(releaseKey)
                    false
                } else {
                    expandedDownloads.add(releaseKey)
                    true
                }
                applyDownloadsState(expanded = nowExpanded)
            }

            binding.buttonToggleDownloads.setOnClickListener { onDownloadsClick() }
            binding.imageDownloadsArrow.setOnClickListener { onDownloadsClick() }

            binding.containerDownloads.removeAllViews()

            val currentDriverPath = StringSetting.DRIVER_PATH.getString()
            val customMeta = driverViewModel.activeCustomMetadata
            val density = binding.root.resources.displayMetrics.density

            release.artifacts.forEach { artifact ->
                val installedDriverEntry = driverViewModel.findInstalledDriverForArtifact(artifact.name)
                val installedPath = installedDriverEntry?.first
                val alreadyInstalled = installedPath != null

                val isCurrentlyActive = if (currentDriverPath.isNotEmpty() && alreadyInstalled) {
                    currentDriverPath.equals(installedPath, ignoreCase = true) ||
                        File(currentDriverPath).name.equals(artifact.name, ignoreCase = true) ||
                        (!customMeta.name.isNullOrEmpty() &&
                            artifact.name.contains(customMeta.name!!, ignoreCase = true) &&
                            !customMeta.version.isNullOrEmpty() &&
                            artifact.name.contains(customMeta.version!!, ignoreCase = true))
                } else {
                    false
                }

                val button = MaterialButton(binding.root.context).apply {
                    text = when {
                        isCurrentlyActive -> context.getString(R.string.in_use_label, artifact.name)
                        alreadyInstalled -> context.getString(R.string.installed_label, artifact.name)
                        else -> artifact.name
                    }
                    setTextAppearance(
                        com.google.android.material.R.style.TextAppearance_Material3_LabelLarge
                    )
                    textAlignment = MaterialButton.TEXT_ALIGNMENT_VIEW_START
                    setBackgroundColor(
                        context.getColor(
                            com.google.android.material.R.color.m3_button_background_color_selector
                        )
                    )
                    setIconResource(
                        if (isCurrentlyActive || alreadyInstalled) {
                            R.drawable.ic_check
                        } else {
                            R.drawable.ic_import
                        }
                    )
                    val accentAttr = when {
                        isCurrentlyActive -> com.google.android.material.R.attr.colorPrimary
                        alreadyInstalled -> com.google.android.material.R.attr.colorTertiary
                        else -> com.google.android.material.R.attr.colorOnSurfaceVariant
                    }
                    val accentColor = MaterialColors.getColor(this, accentAttr)
                    iconTint = ColorStateList.valueOf(accentColor)
                    if (isCurrentlyActive) {
                        strokeWidth = (density * 1.5f).toInt().coerceAtLeast(1)
                        strokeColor = ColorStateList.valueOf(accentColor)
                    } else if (alreadyInstalled) {
                        strokeWidth = (density * 1f).toInt().coerceAtLeast(1)
                        strokeColor = ColorStateList.valueOf(accentColor)
                    }

                    minHeight = (density * 40f).toInt()
                    val vPad = (density * 6f).toInt()
                    setPadding(paddingLeft, vPad, paddingRight, vPad)
                    elevation = 6f
                    layoutParams = ViewGroup.LayoutParams(
                        ViewGroup.LayoutParams.MATCH_PARENT,
                        ViewGroup.LayoutParams.WRAP_CONTENT
                    )
                    isEnabled = true

                    setOnClickListener {
                        if (!isActivityAlive()) return@setOnClickListener

                        if (isCurrentlyActive) {
                            Toast.makeText(
                                context,
                                context.getString(
                                    R.string.in_use_bolt_fmt,
                                    context.getString(R.string.in_use_label, artifact.name)
                                ),
                                Toast.LENGTH_SHORT
                            ).show()
                            return@setOnClickListener
                        }

                        if (alreadyInstalled && installedPath != null) {
                            EdenMaterialDialog.builder(activity)
                                .setTitle(context.getString(R.string.active_driver))
                                .setMessage(context.getString(R.string.apply_driver_confirm, artifact.name))
                                .setPositiveButton(R.string.apply_driver_now) { _, _ ->
                                    lifecycleOwner.lifecycleScope.launch {
                                        val installedOk = withContext(Dispatchers.IO) {
                                            val driverFile = File(installedPath)
                                            val prevPath = StringSetting.DRIVER_PATH.getString()
                                            GpuDriverHelper.clearDriverBlacklist()
                                            StringSetting.DRIVER_PATH.global = true
                                            StringSetting.DRIVER_PATH.setString(installedPath)
                                            val ok = if (driverFile.exists()) {
                                                GpuDriverHelper.installCustomDriver(driverFile)
                                            } else {
                                                false
                                            }
                                            if (ok) {
                                                NativeConfig.saveGlobalConfig()
                                                driverViewModel.reloadDriverData()
                                                driverViewModel.updateDriverNameForGame(null)
                                            } else {
                                                StringSetting.DRIVER_PATH.setString(prevPath)
                                                NativeConfig.saveGlobalConfig()
                                                driverViewModel.reloadDriverData()
                                            }
                                            ok
                                        }
                                        if (!isActivityAlive()) return@launch
                                        if (installedOk) {
                                            Toast.makeText(
                                                activity,
                                                activity.getString(
                                                    R.string.in_use_bolt_fmt,
                                                    activity.getString(R.string.in_use_label, artifact.name)
                                                ),
                                                Toast.LENGTH_SHORT
                                            ).show()
                                            val pos = bindingAdapterPosition
                                            if (pos in releases.indices) {
                                                notifyItemChanged(pos)
                                            } else {
                                                notifyDataSetChanged()
                                            }
                                        } else {
                                            Toast.makeText(
                                                activity,
                                                activity.getString(R.string.select_gpu_driver_error),
                                                Toast.LENGTH_LONG
                                            ).show()
                                        }
                                    }
                                }
                                .setNegativeButton(android.R.string.cancel, null)
                                .show()
                            return@setOnClickListener
                        }

                        val triggerDownload = {
                            if (isActivityAlive()) {
                                startArtifactDownload(artifact, bindingAdapterPosition)
                            }
                        }

                        val gpuModelStr = GpuDriverHelper.getGpuModel() ?: ""
                        val isAdrenoGpu = GpuDriverHelper.isAdrenoGpu()
                        val isMaliGpu = !isAdrenoGpu && (
                            gpuModelStr.contains("mali", ignoreCase = true) ||
                                gpuModelStr.contains("immortalis", ignoreCase = true) ||
                                gpuModelStr.contains("xclipse", ignoreCase = true)
                            )
                        val isMalisx2Pkg = artifact.name.contains("malisx2", ignoreCase = true)
                        val isMaliOnlyPkg = isMalisx2Pkg ||
                            artifact.name.contains("panvk", ignoreCase = true) ||
                            artifact.name.contains("panfrost", ignoreCase = true)
                        val isTurnipPkg = !isMaliOnlyPkg && (
                            artifact.name.contains("turnip", ignoreCase = true) ||
                                artifact.name.contains("freedreno", ignoreCase = true) ||
                                artifact.name.contains("adreno", ignoreCase = true)
                            )

                        if (isMalisx2Pkg && android.os.Build.VERSION.SDK_INT < 29) {
                            EdenMaterialDialog.builder(activity)
                                .setTitle(R.string.warning)
                                .setMessage(R.string.malisx2_min_api_warning)
                                .setPositiveButton(R.string.ok, null)
                                .show()
                        } else if (isAdrenoGpu && isMaliOnlyPkg) {
                            EdenMaterialDialog.builder(activity)
                                .setTitle(R.string.warning)
                                .setMessage(R.string.adreno_mali_incompatible_warning)
                                .setPositiveButton(android.R.string.ok) { _, _ -> triggerDownload() }
                                .setNegativeButton(android.R.string.cancel, null)
                                .show()
                        } else if (isMaliGpu && isTurnipPkg) {
                            EdenMaterialDialog.builder(activity)
                                .setTitle(R.string.warning)
                                .setMessage(R.string.mali_turnip_incompatible_warning)
                                .setPositiveButton(android.R.string.ok) { _, _ -> triggerDownload() }
                                .setNegativeButton(android.R.string.cancel, null)
                                .show()
                        } else {
                            triggerDownload()
                        }
                    }
                }
                binding.containerDownloads.addView(button)
            }
        }

        private fun startArtifactDownload(
            artifact: org.yuzu.yuzu_emu.utils.DriverRepositoryCatalog.Artifact,
            adapterPos: Int
        ) {
            val dialogBinding = DialogProgressBinding.inflate(LayoutInflater.from(activity))
            dialogBinding.progressBar.isIndeterminate = true
            dialogBinding.title.text = activity.getString(R.string.installing_driver)
            dialogBinding.status.text = activity.getString(R.string.downloading)

            val progressDialog = EdenMaterialDialog.builder(activity)
                .setView(dialogBinding.root)
                .setCancelable(false)
                .create()

            progressDialog.show()

            lifecycleOwner.lifecycleScope.launch {
                try {
                    val installResult = withContext(Dispatchers.IO) {
                        val cacheDir = activity.externalCacheDir ?: activity.cacheDir
                        cacheDir.mkdirs()
                        val file = File(cacheDir, artifact.name)
                        val downloadMirrors = listOf(artifact.url.toString())

                        var downloadSuccess = false
                        var lastException: Exception? = null

                        for ((index, dlUrl) in downloadMirrors.withIndex()) {
                            try {
                                withContext(Dispatchers.Main) {
                                    if (isActivityAlive() && progressDialog.isShowing) {
                                        dialogBinding.status.text = if (index > 0) {
                                            activity.getString(R.string.release_dl_mirror_fmt, index)
                                        } else {
                                            activity.getString(R.string.downloading)
                                        }
                                    }
                                }

                                val req = Request.Builder()
                                    .url(dlUrl)
                                    .header("User-Agent", StormNetwork.USER_AGENT)
                                    .header("Accept", "application/octet-stream, */*")
                                    .build()

                                StormNetwork.downloadClient.newCall(req).execute().use { response ->
                                    if (!response.isSuccessful) {
                                        throw IOException("HTTP ${response.code}")
                                    }

                                    val contentType = response.header("Content-Type") ?: ""
                                    if (contentType.contains("text/html", ignoreCase = true)) {
                                        throw IOException(activity.getString(R.string.online_tools_err_html))
                                    }

                                    val body = response.body
                                        ?: throw IOException(activity.getString(R.string.empty_response_body))
                                    val contentLength = body.contentLength()
                                    var totalBytesRead = 0L

                                    body.byteStream().use { input ->
                                        FileOutputStream(file).use { output ->
                                            val buffer = ByteArray(64 * 1024)
                                            var bytesRead: Int
                                            var lastUpdate = System.currentTimeMillis()

                                            while (input.read(buffer).also { bytesRead = it } != -1) {
                                                output.write(buffer, 0, bytesRead)
                                                totalBytesRead += bytesRead
                                                val now = System.currentTimeMillis()
                                                if (now - lastUpdate > 250) {
                                                    lastUpdate = now
                                                    val mbRead = String.format(
                                                        Locale.US,
                                                        "%.1f",
                                                        totalBytesRead / (1024.0 * 1024.0)
                                                    )
                                                    val statusMsg = if (contentLength > 0) {
                                                        val mbTotal = String.format(
                                                            Locale.US,
                                                            "%.1f",
                                                            contentLength / (1024.0 * 1024.0)
                                                        )
                                                        activity.getString(
                                                            R.string.release_dl_progress_mb_fmt,
                                                            mbRead,
                                                            mbTotal
                                                        )
                                                    } else {
                                                        activity.getString(
                                                            R.string.release_dl_done_mb_fmt,
                                                            mbRead
                                                        )
                                                    }
                                                    withContext(Dispatchers.Main) {
                                                        if (isActivityAlive() && progressDialog.isShowing) {
                                                            dialogBinding.status.text = statusMsg
                                                        }
                                                    }
                                                }
                                            }
                                        }
                                    }
                                }

                                if (file.exists() && file.length() > 1024L) {
                                    downloadSuccess = true
                                    break
                                } else {
                                    file.delete()
                                }
                            } catch (e: Exception) {
                                lastException = e
                                file.delete()
                            }
                        }

                        if (!downloadSuccess) {
                            throw lastException
                                ?: IOException(activity.getString(R.string.driver_empty))
                        }

                        withContext(Dispatchers.Main) {
                            if (isActivityAlive() && progressDialog.isShowing) {
                                dialogBinding.status.text = activity.getString(R.string.installing)
                            }
                        }

                        val driverData = GpuDriverHelper.getMetadataFromZip(file)
                        val driverPath =
                            "${GpuDriverHelper.driverStoragePath}${FileUtil.getFilename(file.toUri())}"

                        if (!GpuDriverHelper.copyDriverToInternalStorage(file.toUri())) {
                            throw IOException(
                                activity.getString(R.string.failed_install_driver, artifact.name)
                            )
                        }

                        driverViewModel.addDriverOnly(Pair(driverPath, driverData))
                        Pair(driverPath, driverData)
                    }

                    runCatching { if (progressDialog.isShowing) progressDialog.dismiss() }
                    if (!isActivityAlive()) return@launch

                    val (driverPath, driverData) = installResult
                    EdenMaterialDialog.builder(activity)
                        .setTitle(R.string.apply_driver_title)
                        .setMessage(R.string.apply_driver_message)
                        .setPositiveButton(R.string.apply_driver_globally) { _, _ ->
                            applyInstalledDriver(driverPath, driverData, globally = true, adapterPos)
                        }
                        .setNeutralButton(R.string.apply_driver_keep_custom) { _, _ ->
                            applyInstalledDriver(driverPath, driverData, globally = false, adapterPos)
                        }
                        .setNegativeButton(R.string.close) { _, _ ->
                            if (adapterPos in releases.indices) {
                                notifyItemChanged(adapterPos)
                            }
                        }
                        .show()
                } catch (e: Exception) {
                    runCatching { if (progressDialog.isShowing) progressDialog.dismiss() }
                    if (!isActivityAlive()) return@launch

                    EdenMaterialDialog.builder(activity)
                        .setTitle(activity.getString(R.string.driver_failed_title))
                        .setMessage(e.message)
                        .setPositiveButton(R.string.ok) { dialog, _ -> dialog.cancel() }
                        .show()
                } finally {
                    runCatching { if (progressDialog.isShowing) progressDialog.dismiss() }
                }
            }
        }

        private fun applyInstalledDriver(
            driverPath: String,
            driverData: org.yuzu.yuzu_emu.utils.GpuDriverMetadata,
            globally: Boolean,
            adapterPos: Int
        ) {
            lifecycleOwner.lifecycleScope.launch {
                withContext(Dispatchers.IO) {
                    if (NativeConfig.isPerGameConfigLoaded()) {
                        NativeConfig.unloadPerGameConfig()
                    }
                    StringSetting.DRIVER_PATH.global = true
                    StringSetting.DRIVER_PATH.setString(driverPath)
                    if (globally) {
                        GpuDriverHelper.applyDriverGloballyToAllCustomConfigs(driverPath)
                    }
                    NativeConfig.saveGlobalConfig()

                    val driverFile = File(driverPath)
                    if (driverFile.exists()) {
                        GpuDriverHelper.installCustomDriver(driverFile)
                    }
                    driverViewModel.wipeAllShaders()
                    driverViewModel.reloadDriverData()

                    val newPos = driverViewModel.driverList.value.indexOfFirst {
                        it.title == driverData.name || it.version == driverData.version
                    }.takeIf { it != -1 } ?: driverViewModel.driverData.indexOfFirst {
                        it.first.equals(driverPath, ignoreCase = true) ||
                            File(it.first).name.equals(File(driverPath).name, ignoreCase = true)
                    }.let { if (it != -1) it + 1 else -1 }

                    if (newPos != -1 && newPos < driverViewModel.driverList.value.size) {
                        driverViewModel.onDriverSelected(newPos, skipShaderWipe = true)
                    }
                    NativeConfig.saveGlobalConfig()
                }
                if (isActivityAlive()) {
                    if (adapterPos in releases.indices) {
                        notifyItemChanged(adapterPos)
                    } else {
                        notifyDataSetChanged()
                    }
                }
            }
        }

        fun clear() {
            binding.textBody.setOnClickListener(null)
            binding.buttonToggleDownloads.setOnClickListener(null)
            binding.imageDownloadsArrow.setOnClickListener(null)
            binding.containerDownloads.removeAllViews()
        }
    }

    override fun onCreateViewHolder(parent: ViewGroup, viewType: Int): ReleaseViewHolder {
        val binding = ItemReleaseBinding.inflate(
            LayoutInflater.from(parent.context),
            parent,
            false
        )
        return ReleaseViewHolder(binding)
    }

    override fun onBindViewHolder(holder: ReleaseViewHolder, position: Int) {
        holder.bind(releases[position])
    }

    override fun onViewRecycled(holder: ReleaseViewHolder) {
        super.onViewRecycled(holder)
        holder.clear()
    }

    override fun getItemCount(): Int = releases.size
}
