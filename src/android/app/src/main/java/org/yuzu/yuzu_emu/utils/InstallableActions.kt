// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.utils

import android.content.Intent
import android.net.Uri
import android.widget.Toast
import androidx.documentfile.provider.DocumentFile
import androidx.fragment.app.FragmentActivity
import androidx.fragment.app.FragmentManager
import org.yuzu.yuzu_emu.NativeLibrary
import org.yuzu.yuzu_emu.R
import org.yuzu.yuzu_emu.fragments.MessageDialogFragment
import org.yuzu.yuzu_emu.fragments.ProgressDialogFragment
import org.yuzu.yuzu_emu.model.AddonViewModel
import org.yuzu.yuzu_emu.model.DriverViewModel
import org.yuzu.yuzu_emu.model.GamesViewModel
import org.yuzu.yuzu_emu.model.HomeViewModel
import org.yuzu.yuzu_emu.model.InstallResult
import org.yuzu.yuzu_emu.model.TaskState
import java.io.BufferedInputStream
import java.io.BufferedOutputStream
import java.io.File
import java.io.FilenameFilter
import java.util.zip.ZipEntry
import java.util.zip.ZipInputStream

object InstallableActions {
    private fun verifyGameContentAndInstall(
        activity: FragmentActivity,
        fragmentManager: FragmentManager,
        documents: List<Uri>,
        programId: String?,
        onInstallConfirmed: () -> Unit
    ) {
        if (documents.isEmpty()) {
            return
        }

        if (programId == null) {
            onInstallConfirmed()
            return
        }

        ProgressDialogFragment.newInstance(
            activity,
            R.string.verifying_content,
            false
        ) { _, _ ->
            var updatesMatchProgram = true
            for (document in documents) {
                val valid = NativeLibrary.doesUpdateMatchProgram(
                    programId,
                    document.toString()
                )
                if (!valid) {
                    updatesMatchProgram = false
                    break
                }
            }

            activity.runOnUiThread {
                if (updatesMatchProgram) {
                    onInstallConfirmed()
                } else {
                    MessageDialogFragment.newInstance(
                        activity,
                        titleId = R.string.content_install_notice,
                        descriptionId = R.string.content_install_notice_description,
                        positiveAction = onInstallConfirmed,
                        negativeAction = {}
                    ).show(fragmentManager, MessageDialogFragment.TAG)
                }
            }
            return@newInstance Any()
        }.show(fragmentManager, ProgressDialogFragment.TAG)
    }

    fun verifyAndInstallContent(
        activity: FragmentActivity,
        fragmentManager: FragmentManager,
        addonViewModel: AddonViewModel,
        documents: List<Uri>,
        programId: String?
    ) {
        verifyGameContentAndInstall(
            activity = activity,
            fragmentManager = fragmentManager,
            documents = documents,
            programId = programId
        ) {
            installContent(
                activity = activity,
                fragmentManager = fragmentManager,
                addonViewModel = addonViewModel,
                documents = documents
            )
        }
    }

    fun processKey(
        activity: FragmentActivity,
        fragmentManager: FragmentManager,
        gamesViewModel: GamesViewModel,
        result: Uri,
        extension: String = "keys"
    ) {
        if (result.scheme == "content") {
            runCatching {
                activity.contentResolver.takePersistableUriPermission(
                    result,
                    Intent.FLAG_GRANT_READ_URI_PERMISSION
                )
            }
        }

        val resultCode = NativeLibrary.installKeys(result.toString(), extension)
        if (resultCode == 0) {
            Toast.makeText(
                activity.applicationContext,
                R.string.keys_install_success,
                Toast.LENGTH_SHORT
            ).show()
            gamesViewModel.reloadGames(true)
            return
        }

        val resultString = activity.resources.getStringArray(R.array.installKeysResults)[resultCode]
        MessageDialogFragment.newInstance(
            titleId = R.string.keys_failed,
            descriptionString = resultString,
            helpLinkId = R.string.keys_missing_help
        ).show(fragmentManager, MessageDialogFragment.TAG)
    }

    fun processKeysFolder(
        activity: FragmentActivity,
        fragmentManager: FragmentManager,
        gamesViewModel: GamesViewModel,
        treeUri: Uri
    ) {
        if (treeUri.scheme == "file") {
            val srcDir = File(treeUri.path ?: "")
            if (!srcDir.exists() || !srcDir.isDirectory) {
                Toast.makeText(activity, R.string.keys_failed, Toast.LENGTH_SHORT).show()
                return
            }
            val userDir = DirectoryInitialization.userDirectory
            val targetDir = File(userDir, "keys").apply { mkdirs() }
            Thread {
                var keysCopied = 0
                srcDir.listFiles()?.forEach { file ->
                    val name = file.name.lowercase()
                    if (file.isFile && (name == "prod.keys" || name == "title.keys" || name.endsWith(".keys"))) {
                        try {
                            val dest = File(targetDir, file.name)
                            if (file.canonicalPath != dest.canonicalPath) {
                                file.copyTo(dest, overwrite = true)
                            }
                            keysCopied++
                        } catch (e: Exception) {
                            Log.warning("[InstallableActions] Failed copying key ${file.name}: ${e.message}")
                        }
                    }
                }
                NativeLibrary.reloadKeys()
                val ok = keysCopied > 0 && NativeLibrary.areKeysPresent()
                activity.runOnUiThread {
                    if (ok) {
                        Toast.makeText(activity, R.string.keys_install_success, Toast.LENGTH_SHORT).show()
                        gamesViewModel.reloadGames(true)
                    } else {
                        Toast.makeText(activity, R.string.keys_failed, Toast.LENGTH_SHORT).show()
                    }
                }
            }.start()
            return
        }
        val rootDoc = DocumentFile.fromTreeUri(activity, treeUri)
        if (rootDoc == null || !rootDoc.isDirectory) {
            Toast.makeText(activity, R.string.keys_failed, Toast.LENGTH_SHORT).show()
            return
        }
        val userDir = DirectoryInitialization.userDirectory
        val targetDir = File(userDir, "keys").apply { mkdirs() }
        val targetCanon = targetDir.canonicalFile
        val targetPrefix = targetCanon.path.trimEnd(File.separatorChar) + File.separatorChar
        Thread {
            var keysCopied = 0
            rootDoc.listFiles().forEach { file ->
                val rawName = file.name ?: return@forEach
                val lower = rawName.lowercase()
                if (rawName.contains('/') || rawName.contains('\\') || rawName.contains("..") ||
                    rawName.contains('\u0000')
                ) {
                    Log.warning("[InstallableActions] Blocked unsafe key name: $rawName")
                    return@forEach
                }
                if (lower == "prod.keys" || lower == "title.keys" || lower.endsWith(".keys")) {
                    try {
                        val targetFile = File(targetCanon, rawName).canonicalFile
                        if (!targetFile.path.startsWith(targetPrefix)) {
                            Log.warning("[InstallableActions] Blocked key traversal: $rawName")
                            return@forEach
                        }
                        activity.contentResolver.openInputStream(file.uri)?.use { input ->
                            targetFile.outputStream().use { output ->
                                input.copyTo(output)
                            }
                        }
                        keysCopied++
                    } catch (err: Exception) {
                        Log.warning("[InstallableActions] ${err.message ?: "error"}")
                    }
                }
            }
            NativeLibrary.reloadKeys()
            val ok = keysCopied > 0 && NativeLibrary.areKeysPresent()
            activity.runOnUiThread {
                if (ok) {
                    Toast.makeText(activity, R.string.keys_install_success, Toast.LENGTH_SHORT).show()
                    gamesViewModel.reloadGames(true)
                } else {
                    Toast.makeText(activity, R.string.keys_failed, Toast.LENGTH_SHORT).show()
                }
            }
        }.start()
    }

    fun processFirmwareFolder(
        activity: FragmentActivity,
        fragmentManager: FragmentManager,
        homeViewModel: HomeViewModel,
        treeUri: Uri,
        onComplete: (() -> Unit)? = null
    ) {
        val firmwarePath = File(NativeConfig.getNandDir() + "/system/Contents/registered/")
        firmwarePath.mkdirs()

        ProgressDialogFragment.newInstance(
            activity,
            R.string.firmware_installing
        ) { progressCallback, _ ->
            var messageToShow: Any
            try {
                if (treeUri.scheme == "file") {
                    val srcDir = File(treeUri.path ?: "")
                    val directNcas = srcDir.listFiles()?.filter { it.isFile && it.name.endsWith(".nca", ignoreCase = true) } ?: emptyList()
                    if (directNcas.isEmpty()) {
                        messageToShow = MessageDialogFragment.newInstance(
                            activity,
                            titleId = R.string.firmware_installed_failure,
                            descriptionId = R.string.firmware_installed_failure_description
                        )
                    } else {
                        if (srcDir.canonicalPath != firmwarePath.canonicalPath) {
                            firmwarePath.deleteRecursively()
                            firmwarePath.mkdirs()
                            val total = directNcas.size.toLong()
                            directNcas.forEachIndexed { index, f ->
                                f.copyTo(File(firmwarePath, f.name), overwrite = true)
                                progressCallback.invoke(total, (index + 1).toLong())
                            }
                        }
                        NativeLibrary.initializeSystem(true)
                        homeViewModel.setCheckKeys(true)
                        messageToShow = activity.getString(R.string.save_file_imported_success)
                    }
                    activity.runOnUiThread { onComplete?.invoke() }
                    return@newInstance messageToShow
                }
                val rootDoc = DocumentFile.fromTreeUri(activity, treeUri)
                val ncaFiles = rootDoc?.listFiles()?.filter { it.name?.endsWith(".nca", ignoreCase = true) == true } ?: emptyList()
                if (ncaFiles.isEmpty()) {
                    messageToShow = MessageDialogFragment.newInstance(
                        activity,
                        titleId = R.string.firmware_installed_failure,
                        descriptionId = R.string.firmware_installed_failure_description
                    )
                } else {
                    firmwarePath.deleteRecursively()
                    firmwarePath.mkdirs()
                    val total = ncaFiles.size.toLong()
                    ncaFiles.forEachIndexed { index, docFile ->
                        val targetFile = File(firmwarePath, docFile.name!!)
                        activity.contentResolver.openInputStream(docFile.uri)?.use { input ->
                            targetFile.outputStream().use { output ->
                                input.copyTo(output)
                            }
                        }
                        progressCallback.invoke(total, (index + 1).toLong())
                    }
                    NativeLibrary.initializeSystem(true)
                    homeViewModel.setCheckKeys(true)
                    messageToShow = activity.getString(R.string.save_file_imported_success)
                }
            } catch (_: Exception) {
                messageToShow = activity.getString(R.string.fatal_error)
            }
            messageToShow
        }.apply {
            onDialogComplete = onComplete
        }.show(fragmentManager, ProgressDialogFragment.TAG)
    }

    fun processFirmware(
        activity: FragmentActivity,
        fragmentManager: FragmentManager,
        homeViewModel: HomeViewModel,
        result: Uri,
        onComplete: (() -> Unit)? = null
    ) {
        val cacheFirmwareDir = File("${activity.cacheDir.path}/registered/")

        ProgressDialogFragment.newInstance(
            activity,
            R.string.firmware_installing
        ) { progressCallback, _ ->
            var messageToShow: Any
            try {
                cacheFirmwareDir.deleteRecursively()
                cacheFirmwareDir.mkdirs()
                FileUtil.unzipToInternalStorage(
                    result.toString(),
                    cacheFirmwareDir,
                    progressCallback
                )
                val ncaFiles = cacheFirmwareDir.walkTopDown()
                    .filter { it.isFile && it.name.endsWith(".nca", ignoreCase = true) }
                    .toList()
                if (ncaFiles.isEmpty()) {
                    messageToShow = MessageDialogFragment.newInstance(
                        activity,
                        titleId = R.string.firmware_installed_failure,
                        descriptionId = R.string.firmware_installed_failure_description
                    )
                } else {
                    val targetDirs = mutableListOf<File>()
                    val primaryNand = File(NativeConfig.getNandDir(), "system/Contents/registered/")
                    targetDirs.add(primaryNand)

                    val internalNand = File(activity.filesDir, "nand/system/Contents/registered/")
                    if (!targetDirs.any { it.canonicalPath == internalNand.canonicalPath }) {
                        targetDirs.add(internalNand)
                    }

                    val extDir = activity.getExternalFilesDir(null)
                    if (extDir != null) {
                        val extNand = File(extDir, "nand/system/Contents/registered/")
                        if (!targetDirs.any { it.canonicalPath == extNand.canonicalPath }) {
                            targetDirs.add(extNand)
                        }
                    }

                    val userDir = DirectoryInitialization.userDirectory
                    if (!userDir.isNullOrEmpty()) {
                        val userNand = File(userDir, "nand/system/Contents/registered/")
                        if (!targetDirs.any { it.canonicalPath == userNand.canonicalPath }) {
                            targetDirs.add(userNand)
                        }
                    }

                    for (targetDir in targetDirs) {
                        targetDir.mkdirs()
                        for (nca in ncaFiles) {
                            nca.copyTo(File(targetDir, nca.name), overwrite = true)
                        }
                    }

                    NativeLibrary.initializeSystem(true)
                    homeViewModel.setCheckKeys(true)
                    messageToShow = activity.getString(R.string.save_file_imported_success)
                }
            } catch (_: Exception) {
                messageToShow = activity.getString(R.string.fatal_error)
            } finally {
                cacheFirmwareDir.deleteRecursively()
            }
            messageToShow
        }.apply {
            onDialogComplete = onComplete
        }.show(fragmentManager, ProgressDialogFragment.TAG)
    }

    fun uninstallFirmware(
        activity: FragmentActivity,
        fragmentManager: FragmentManager,
        homeViewModel: HomeViewModel
    ) {
        val targetDirs = mutableListOf<File>()
        targetDirs.add(File(NativeConfig.getNandDir(), "system/Contents/registered/"))
        targetDirs.add(File(activity.filesDir, "nand/system/Contents/registered/"))
        activity.getExternalFilesDir(null)?.let {
            targetDirs.add(File(it, "nand/system/Contents/registered/"))
        }
        val userDir = DirectoryInitialization.userDirectory
        if (!userDir.isNullOrEmpty()) {
            targetDirs.add(File(userDir, "nand/system/Contents/registered/"))
        }

        ProgressDialogFragment.newInstance(
            activity,
            R.string.firmware_uninstalling
        ) { _, _ ->
            val messageToShow: Any = try {
                var deletedAny = false
                for (dir in targetDirs) {
                    if (dir.exists()) {
                        dir.deleteRecursively()
                        deletedAny = true
                    }
                }
                if (deletedAny) {
                    NativeLibrary.initializeSystem(true)
                    homeViewModel.setCheckKeys(true)
                    activity.getString(R.string.save_file_imported_success)
                } else {
                    MessageDialogFragment.newInstance(
                        activity,
                        titleId = R.string.firmware_uninstalled_failure
                    )
                }
            } catch (_: Exception) {
                activity.getString(R.string.fatal_error)
            }
            messageToShow
        }.show(fragmentManager, ProgressDialogFragment.TAG)
    }

    fun installContent(
        activity: FragmentActivity,
        fragmentManager: FragmentManager,
        addonViewModel: AddonViewModel,
        documents: List<Uri>
    ) {
        ProgressDialogFragment.newInstance(
            activity,
            R.string.installing_game_content
        ) { progressCallback, messageCallback ->
            var installSuccess = 0
            var installOverwrite = 0
            var errorBaseGame = 0
            var error = 0
            documents.forEach {
                messageCallback.invoke(FileUtil.getFilename(it))
                when (
                    InstallResult.from(
                        NativeLibrary.installFileToNand(
                            it.toString(),
                            progressCallback
                        )
                    )
                ) {
                    InstallResult.Success -> installSuccess += 1
                    InstallResult.Overwrite -> installOverwrite += 1
                    InstallResult.BaseInstallAttempted -> errorBaseGame += 1
                    InstallResult.Failure -> error += 1
                }
            }

            addonViewModel.refreshAddons(force = true)

            val separator = System.lineSeparator() ?: "\n"
            val installResult = StringBuilder()
            if (installSuccess > 0) {
                installResult.append(
                    activity.getString(
                        R.string.install_game_content_success_install,
                        installSuccess
                    )
                )
                installResult.append(separator)
            }
            if (installOverwrite > 0) {
                installResult.append(
                    activity.getString(
                        R.string.install_game_content_success_overwrite,
                        installOverwrite
                    )
                )
                installResult.append(separator)
            }
            val errorTotal = errorBaseGame + error
            if (errorTotal > 0) {
                installResult.append(separator)
                installResult.append(
                    activity.getString(
                        R.string.install_game_content_failed_count,
                        errorTotal
                    )
                )
                installResult.append(separator)
                if (errorBaseGame > 0) {
                    installResult.append(separator)
                    installResult.append(activity.getString(R.string.install_game_content_failure_base))
                    installResult.append(separator)
                }
                if (error > 0) {
                    installResult.append(
                        activity.getString(R.string.install_game_content_failure_description)
                    )
                    installResult.append(separator)
                }
                return@newInstance MessageDialogFragment.newInstance(
                    activity,
                    titleId = R.string.install_game_content_failure,
                    descriptionString = installResult.toString().trim(),
                    helpLinkId = R.string.install_game_content_help_link
                )
            } else {
                return@newInstance MessageDialogFragment.newInstance(
                    activity,
                    titleId = R.string.install_game_content_success,
                    descriptionString = installResult.toString().trim()
                )
            }
        }.show(fragmentManager, ProgressDialogFragment.TAG)
    }

    fun exportUserData(
        activity: FragmentActivity,
        fragmentManager: FragmentManager,
        result: Uri
    ) {
        val userDirectory = DirectoryInitialization.userDirectory
        if (userDirectory == null) {
            Toast.makeText(
                activity.applicationContext,
                R.string.fatal_error,
                Toast.LENGTH_SHORT
            ).show()
            return
        }

        ProgressDialogFragment.newInstance(
            activity,
            R.string.exporting_user_data,
            true
        ) { progressCallback, _ ->
            val zipResult = FileUtil.zipFromInternalStorage(
                File(userDirectory),
                userDirectory,
                BufferedOutputStream(activity.contentResolver.openOutputStream(result)),
                progressCallback,
                compression = false
            )
            return@newInstance when (zipResult) {
                TaskState.Completed -> activity.getString(R.string.user_data_export_success)
                TaskState.Failed -> R.string.export_failed
                TaskState.Cancelled -> R.string.user_data_export_cancelled
            }
        }.show(fragmentManager, ProgressDialogFragment.TAG)
    }

    fun importUserData(
        activity: FragmentActivity,
        fragmentManager: FragmentManager,
        gamesViewModel: GamesViewModel,
        driverViewModel: DriverViewModel,
        result: Uri
    ) {
        val userDirectory = DirectoryInitialization.userDirectory
        if (userDirectory == null) {
            Toast.makeText(
                activity.applicationContext,
                R.string.fatal_error,
                Toast.LENGTH_SHORT
            ).show()
            return
        }

        ProgressDialogFragment.newInstance(
            activity,
            R.string.importing_user_data
        ) { progressCallback, _ ->
            val checkStream = ZipInputStream(
                BufferedInputStream(activity.contentResolver.openInputStream(result))
            )
            var isYuzuBackup = false
            checkStream.use { stream ->
                var ze: ZipEntry? = null
                while (stream.nextEntry?.also { ze = it } != null) {
                    val itemName = ze!!.name.trim().replace('\\', '/')
                    if (itemName.endsWith("config/config.ini") ||
                        itemName.endsWith("config/qt-config.ini") ||
                        itemName.contains("nand/user/save") ||
                        itemName.contains("sdmc/") ||
                        itemName.endsWith("keys/prod.keys") ||
                        itemName.endsWith("prod.keys")) {
                        isYuzuBackup = true
                        return@use
                    }
                }
            }
            if (!isYuzuBackup) {
                return@newInstance MessageDialogFragment.newInstance(
                    activity,
                    titleId = R.string.invalid_yuzu_backup,
                    descriptionId = R.string.user_data_import_failed_description
                )
            }

            val savesDir = File(userDirectory, "nand/user/save")
            val backupSavesDir = File(activity.cacheDir, "storm_save_backup_${System.currentTimeMillis()}")
            var hasSavesBackup = false
            if (savesDir.exists() && savesDir.isDirectory) {
                try {
                    backupSavesDir.mkdirs()
                    savesDir.copyRecursively(backupSavesDir, overwrite = true)
                    hasSavesBackup = true
                } catch (e: Exception) {
                    Log.error("[InstallableActions] Failed to backup user saves: ${e.message}")
                }
            }

            val stagingDir = File(activity.cacheDir, "storm_import_staging_${System.currentTimeMillis()}")
            stagingDir.mkdirs()
            NativeConfig.unloadGlobalConfig()

            try {
                FileUtil.unzipToInternalStorage(
                    result.toString(),
                    stagingDir,
                    progressCallback
                )

                // If imported backup didn't contain saves, preserve existing saves from backup
                val stagingSaves = File(stagingDir, "nand/user/save")
                if ((!stagingSaves.exists() || stagingSaves.listFiles().isNullOrEmpty()) && hasSavesBackup) {
                    stagingSaves.mkdirs()
                    backupSavesDir.copyRecursively(stagingSaves, overwrite = true)
                }

                // Copy verified staging content into userDirectory safely
                stagingDir.copyRecursively(File(userDirectory), overwrite = true)
            } catch (_: Exception) {
                if (hasSavesBackup && (!savesDir.exists() || savesDir.listFiles().isNullOrEmpty())) {
                    savesDir.mkdirs()
                    backupSavesDir.copyRecursively(savesDir, overwrite = true)
                }
                return@newInstance MessageDialogFragment.newInstance(
                    activity,
                    titleId = R.string.import_failed,
                    descriptionId = R.string.user_data_import_failed_description
                )
            } finally {
                stagingDir.deleteRecursively()
                backupSavesDir.deleteRecursively()
            }

            NativeLibrary.initializeSystem(true)
            NativeConfig.initializeGlobalConfig()
            gamesViewModel.reloadGames(false)
            driverViewModel.reloadDriverData()

            return@newInstance activity.getString(R.string.user_data_import_success)
        }.show(fragmentManager, ProgressDialogFragment.TAG)
    }
}
