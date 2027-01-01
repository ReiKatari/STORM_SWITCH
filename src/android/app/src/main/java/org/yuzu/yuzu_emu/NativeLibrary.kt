// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: 2023 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

package org.yuzu.yuzu_emu

import android.content.DialogInterface
import android.net.Uri
import android.provider.DocumentsContract
import android.text.Html
import android.text.TextUtils
import android.text.method.LinkMovementMethod
import android.view.Surface
import android.view.View
import android.widget.TextView
import androidx.annotation.Keep
import androidx.core.net.toUri
import com.google.android.material.dialog.MaterialAlertDialogBuilder
import org.yuzu.yuzu_emu.utils.EdenMaterialDialog
import java.lang.ref.WeakReference
import org.yuzu.yuzu_emu.activities.EmulationActivity
import org.yuzu.yuzu_emu.fragments.CoreErrorDialogFragment
import org.yuzu.yuzu_emu.utils.DocumentsTree
import org.yuzu.yuzu_emu.utils.FileUtil
import org.yuzu.yuzu_emu.utils.Log
import org.yuzu.yuzu_emu.model.InstallResult
import org.yuzu.yuzu_emu.model.Patch
import org.yuzu.yuzu_emu.model.GameVerificationResult
import org.yuzu.yuzu_emu.network.NetPlayManager
import org.yuzu.yuzu_emu.applets.web.WebBrowser

/**
 * Class which contains methods that interact
 * with the native side of the Yuzu code.
 */
object NativeLibrary {
    @Keep
    data class RuntimeCheat(
        val id: Int,
        val name: String,
        val enabled: Boolean,
        val isMaster: Boolean,
        val type: Int,
        val parentId: Int
    ) {
        companion object {
            const val CHEAT = 0
            const val SUBMENU = 1
            const val ROOT = -1
        }
    }
    @Keep
    data class UpdateResult(
        var tag: String = "",
        var title: String = "",
        var body: String = "",
        var url: String = "",
        var assets: MutableList<String> = mutableListOf()
    ) {
        fun addAsset(asset: String) {
            assets.add(asset)
        }
    }

    @JvmField
    var sEmulationActivity = WeakReference<EmulationActivity?>(null)

    @Volatile
    var isNativeLoaded: Boolean = false

    init {
        try {
            System.loadLibrary("yuzu-android")
            isNativeLoaded = true
        } catch (ex: UnsatisfiedLinkError) {
            org.yuzu.yuzu_emu.utils.CrashHandler.recordException(
                Thread.currentThread(),
                ex,
                extraNotes = "NativeLibrary System.loadLibrary(yuzu-android) failed"
            )
            error("[NativeLibrary] $ex")
        } catch (ex: Exception) {
            org.yuzu.yuzu_emu.utils.CrashHandler.recordException(
                Thread.currentThread(),
                ex,
                extraNotes = "NativeLibrary System.loadLibrary(yuzu-android) failed"
            )
            error("[NativeLibrary] $ex")
        }
        registerQuickSettingsHooks()
    }

    private fun registerQuickSettingsHooks() {
        org.yuzu.yuzu_emu.dialogs.QuickSettingsHooks.onOpenPostProcessingDialog = { frag ->
            org.yuzu.yuzu_emu.dialogs.PostProcessingDialogFragment.newInstance()
                .show(
                    frag.childFragmentManager,
                    org.yuzu.yuzu_emu.dialogs.PostProcessingDialogFragment.TAG
                )
        }
        org.yuzu.yuzu_emu.dialogs.QuickSettingsHooks.isFlushMemoryEnabled = {
            runCatching {
                org.yuzu.yuzu_emu.features.settings.model.BooleanSetting.ENABLE_FLUSH_MEMORY.getBoolean()
            }.getOrDefault(false)
        }
        org.yuzu.yuzu_emu.dialogs.QuickSettingsHooks.onFlushMemory = { frag ->
            if (isRunning()) {
                runCatching { flushMemoryCaches() }
                    .onSuccess {
                        android.widget.Toast.makeText(
                            frag.requireContext(),
                            R.string.flush_memory_done,
                            android.widget.Toast.LENGTH_SHORT
                        ).show()
                    }
                    .onFailure { err ->
                        Log.warning("[NativeLibrary] flushMemoryCaches failed: ${err.message}")
                    }
            }
        }
    }

    @Keep
    @JvmStatic
    fun openContentUri(path: String?, openmode: String?): Int {
        try {
            if (path.isNullOrEmpty()) return -1
            if (path.startsWith("/") || path.startsWith("file://")) {
                val clean = if (path.startsWith("file://")) path.substring(7) else path
                val f = java.io.File(clean)
                if (f.exists()) {
                    val mode = when (openmode) {
                        "rw", "rwa", "wa" -> android.os.ParcelFileDescriptor.MODE_READ_WRITE
                        else -> android.os.ParcelFileDescriptor.MODE_READ_ONLY
                    }
                    return runCatching { android.os.ParcelFileDescriptor.open(f, mode).detachFd() }.getOrDefault(-1)
                }
            }
            return if (DocumentsTree.isNativePath(path)) {
                val res = runCatching { YuzuApplication.documentsTree?.openContentUri(path, openmode) ?: -1 }.getOrDefault(-1)
                if (res != -1) res else FileUtil.openContentUri(path, openmode)
            } else {
                FileUtil.openContentUri(path, openmode)
            }
        } catch (e: Exception) {
            Log.warning("[NativeLibrary] openContentUri failed for $path: ${e.message}")
            return -1
        }
    }

    @Keep
    @JvmStatic
    fun getSize(path: String?): Long {
        try {
            if (path.isNullOrEmpty()) return 0L
            if (path.startsWith("/") || path.startsWith("file://")) {
                val clean = if (path.startsWith("file://")) path.substring(7) else path
                val f = java.io.File(clean)
                if (f.exists()) return f.length()
            }
            return if (DocumentsTree.isNativePath(path)) {
                val size = runCatching { YuzuApplication.documentsTree?.getFileSize(path) ?: 0L }.getOrDefault(0L)
                if (size > 0L) size else FileUtil.getFileSize(path)
            } else {
                FileUtil.getFileSize(path)
            }
        } catch (e: Exception) {
            Log.warning("[NativeLibrary] getSize failed for $path: ${e.message}")
            return 0L
        }
    }

    @Keep
    @JvmStatic
    fun exists(path: String?): Boolean {
        try {
            if (path.isNullOrEmpty()) return false
            if (path.startsWith("/") || path.startsWith("file://")) {
                val clean = if (path.startsWith("file://")) path.substring(7) else path
                if (java.io.File(clean).exists()) return true
            }
            return if (DocumentsTree.isNativePath(path)) {
                val treeExists = runCatching { YuzuApplication.documentsTree?.exists(path) == true }.getOrDefault(false)
                if (treeExists) true else FileUtil.exists(path, suppressLog = true)
            } else {
                FileUtil.exists(path, suppressLog = true)
            }
        } catch (e: Exception) {
            Log.warning("[NativeLibrary] exists check failed for $path: ${e.message}")
            return false
        }
    }

    @Keep
    @JvmStatic
    fun isDirectory(path: String?): Boolean {
        try {
            if (path.isNullOrEmpty()) return false
            if (path.startsWith("/") || path.startsWith("file://")) {
                val clean = if (path.startsWith("file://")) path.substring(7) else path
                val f = java.io.File(clean)
                if (f.exists()) return f.isDirectory
            }
            return if (DocumentsTree.isNativePath(path)) {
                val treeIsDir = runCatching { YuzuApplication.documentsTree?.isDirectory(path) == true }.getOrDefault(false)
                if (treeIsDir) true else FileUtil.isDirectory(path)
            } else {
                FileUtil.isDirectory(path)
            }
        } catch (e: Exception) {
            Log.warning("[NativeLibrary] isDirectory check failed for $path: ${e.message}")
            return false
        }
    }

    @Keep
    @JvmStatic
    fun getParentDirectory(path: String?): String {
        if (path.isNullOrEmpty()) return ""
        try {
            if (path.startsWith("/") || path.startsWith("file://")) {
                val clean = if (path.startsWith("file://")) path.substring(7) else path
                val p = java.io.File(clean).parent
                if (p != null) return p
            }
            if (path.startsWith("content://")) {
                val uri = runCatching { Uri.parse(path) }.getOrNull()
                if (uri != null) {
                    try {
                        val ctx = YuzuApplication.appContext
                        if (DocumentsContract.isTreeUri(uri) && DocumentsContract.isDocumentUri(ctx, uri)) {
                            val docId = DocumentsContract.getDocumentId(uri)
                            val treeDocId = DocumentsContract.getTreeDocumentId(uri)
                            if (docId == treeDocId) {
                                return ""
                            }
                            val slashIdx = docId.lastIndexOf('/')
                            if (slashIdx > 0) {
                                val parentDocId = docId.substring(0, slashIdx)
                                return DocumentsContract.buildDocumentUriUsingTree(uri, parentDocId).toString()
                            } else {
                                return DocumentsContract.buildDocumentUriUsingTree(uri, treeDocId).toString()
                            }
                        }
                    } catch (e: Exception) {
                        Log.warning("[NativeLibrary] Tree URI parent lookup failed: ${e.message}")
                    }
                }

                val docMarker = "/document/"
                val docIdx = path.indexOf(docMarker)
                if (docIdx > 0) {
                    val prefix = path.substring(0, docIdx + docMarker.length)
                    val docId = path.substring(docIdx + docMarker.length)
                    val lastEncSlash = docId.lastIndexOf("%2F", ignoreCase = true)
                    if (lastEncSlash > 0) {
                        return prefix + docId.substring(0, lastEncSlash)
                    }
                    val lastSlash = docId.lastIndexOf('/')
                    if (lastSlash > 0) {
                        return prefix + docId.substring(0, lastSlash)
                    }
                    val treeMarker = "/tree/"
                    val treeIdx = path.indexOf(treeMarker)
                    if (treeIdx > 0 && treeIdx < docIdx) {
                        val treeSegment = path.substring(treeIdx + treeMarker.length, docIdx)
                        return prefix + treeSegment
                    }
                    return ""
                }

                val treeMarker = "/tree/"
                val treeIdx = path.indexOf(treeMarker)
                if (treeIdx > 0) {
                    val prefix = path.substring(0, treeIdx + treeMarker.length)
                    val treeId = path.substring(treeIdx + treeMarker.length)
                    val lastEncSlash = treeId.lastIndexOf("%2F", ignoreCase = true)
                    if (lastEncSlash > 0) {
                        return prefix + treeId.substring(0, lastEncSlash)
                    }
                    val lastSlash = treeId.lastIndexOf('/')
                    if (lastSlash > 0) {
                        return prefix + treeId.substring(0, lastSlash)
                    }
                }

                val lastSlash = path.lastIndexOf('/')
                if (lastSlash > "content://".length) {
                    return path.substring(0, lastSlash)
                }
                return ""
            }
            return if (DocumentsTree.isNativePath(path)) {
                try {
                    YuzuApplication.documentsTree?.getParentDirectory(path) ?: path
                } catch (e: Exception) {
                    Log.warning("[NativeLibrary] DocumentsTree getParentDirectory failed: ${e.message}")
                    path
                }
            } else {
                path
            }
        } catch (e: Exception) {
            Log.warning("[NativeLibrary] getParentDirectory failed for $path: ${e.message}")
            return ""
        }
    }

    @Keep
    @JvmStatic
    fun getFilename(path: String?): String {
        if (path.isNullOrEmpty()) return ""
        try {
            if (path.startsWith("/") || path.startsWith("file://")) {
                val clean = if (path.startsWith("file://")) path.substring(7) else path
                return java.io.File(clean).name
            }
            return if (DocumentsTree.isNativePath(path)) {
                val name = runCatching { YuzuApplication.documentsTree?.getFilename(path) }.getOrNull()
                if (!name.isNullOrEmpty()) name else FileUtil.getFilename(Uri.parse(path))
            } else {
                FileUtil.getFilename(Uri.parse(path))
            }
        } catch (e: Exception) {
            Log.warning("[NativeLibrary] getFilename failed for $path: ${e.message}")
            return ""
        }
    }

    @Keep
    @JvmStatic
    fun copyFileToStorage(source: String, destdir: String): Boolean {
        return FileUtil.copyUriToInternalStorage(
            source.toUri(),
            destdir
        ) != null
    }

    @Keep
    @JvmStatic
    fun getFileExtension(source: String): String {
        return FileUtil.getExtension(source.toUri())
    }

    external fun setAppDirectory(directory: String)

    /**
     * Installs a nsp or xci file to nand
     * @param filename String representation of file uri
     * @return int representation of [InstallResult]
     */
    external fun installFileToNand(
        filename: String,
        callback: (max: Long, progress: Long) -> Boolean
    ): Int

    external fun doesUpdateMatchProgram(programId: String, updatePath: String): Boolean

    external fun initializeGpuDriver(
        hookLibDir: String?,
        customDriverDir: String?,
        customDriverName: String?,
        fileRedirectDir: String?
    )

    external fun reloadKeys(): Boolean

    external fun initializeSystem(reload: Boolean)

    /**
     * Begins emulation.
     */
    external fun run(path: String?, programIndex: Int, frontendInitiated: Boolean)

    external fun runWithMetadata(
        path: String?,
        programIndex: Int,
        frontendInitiated: Boolean,
        programId: String?,
        title: String?
    )

    external fun isSwitch2Program(programId: String, path: String): Boolean

    external fun supportsVulkanSparseResidency(): Boolean

    // Surface Handling
    external fun surfaceChanged(surf: Surface?, width: Int, height: Int)
    fun surfaceChanged(surf: Surface?) = surfaceChanged(surf, 0, 0)

    external fun surfaceDestroyed()

    external fun getAppletCaptureBuffer(): ByteArray
    external fun getAppletCaptureWidth(): Int
    external fun getAppletCaptureHeight(): Int

    /**
     * Unpauses emulation from a paused state.
     */
    external fun unpauseEmulation()

    /**
     * Reloads active cheats in real-time during emulation.
     */
    external fun reloadCheats()

    /**
     * Pauses emulation.
     */
    external fun pauseEmulation()

    /**
     * Stops emulation.
     */
    external fun stopEmulation()

    /**
     * Returns true if emulation is running (or is paused).
     */
    external fun isRunning(): Boolean

    /**
     * Returns true if emulation is paused.
     */
    external fun isPaused(): Boolean

    @JvmStatic
    external fun getRuntimeCheats(): Array<RuntimeCheat>

    @JvmStatic
    external fun setRuntimeCheatEnabled(id: Int, enabled: Boolean): Boolean

    /**
     * Returns the performance stats for the current game
     */
    external fun getPerfStats(): DoubleArray

    /**
     * Returns the number of shaders being built
     */
    external fun getShadersBuilding(): Int

    /**
     * Returns the current CPU backend.
     */
    external fun getCpuBackend(): String

    /**
     * Returns the current GPU Driver.
     */
    external fun getGpuDriver(): String

    external fun getEmulationBuildId(): String
    external fun applySettings()

    external fun logSettings()

    external fun refreshThreadPolicies()

    external fun getDebugKnobAt(index: Int): Boolean

    /**
     * Set the current speed limit to the configured turbo speed.
     */
    external fun setTurboSpeedLimit(enabled: Boolean)

    /**
     * Set the current speed limit to the configured slow speed.
     */
    external fun setSlowSpeedLimit(enabled: Boolean)

    /**
     * Set the current speed limit to the configured standard speed.
     */
    external fun setStandardSpeedLimit(enabled: Boolean)

    external fun isTurboMode(): Boolean
    external fun isSlowMode(): Boolean

    /**
     * Returns Vulkan driver version / API version / GPU model
     */
    external fun getVulkanDriverVersion(): String
    external fun getVulkanApiVersion(): String
    external fun getGpuModel(): String
    external fun getSystemDriverName(): String
    @JvmStatic external fun getActiveVulkanDriverSummary(): String

    external fun flushRomMetadataCache()
    external fun refreshGamesMetadataBatch(
        paths: Array<String>,
        programIds: Array<String>
    ): Array<String>

    /**
     * Returns a summary of detailed information about the CPU.
     */
    external fun getCpuSummary(): String

    /**
     * Checks for available updates.
     */
    external fun checkForUpdate(): UpdateResult?

    /**
     * Returns whether the update checker is enabled through CMAKE options.
     */
    external fun isUpdateCheckerEnabled(): Boolean

    /**
     * Returns whether or not this is a nightly build.
     */
    external fun isNightlyBuild(): Boolean

    /**
     * Returns the build version generated by CMake (BUILD_VERSION).
     */
    external fun getBuildVersion(): String

    enum class CoreError {
        ErrorSystemFiles,
        ErrorSavestate,
        ErrorUnknown
    }

    /**
     *  playtime tracking
     */
    external fun playTimeManagerInit()
    external fun playTimeManagerStart()
    external fun playTimeManagerStop()
    external fun playTimeManagerGetPlayTime(programId: String): Long
    external fun playTimeManagerGetCurrentTitleId(): Long
    external fun playTimeManagerResetProgramPlayTime(programId: String)
    external fun playTimeManagerSetPlayTime(programId: String, playTimeSeconds: Long)

    var coreErrorAlertResult = false
    val coreErrorAlertLock = Object()

    private fun onCoreErrorImpl(title: String, message: String) {
        val emulationActivity = sEmulationActivity.get()
        if (emulationActivity == null) {
            Log.error("[NativeLibrary] EmulationActivity not present")
            return
        }

        val fragment = CoreErrorDialogFragment.newInstance(title, message)
        fragment.show(emulationActivity.supportFragmentManager, "coreError")
    }

    /**
     * Handles a core error.
     *
     * @return true: continue; false: abort
     */
    fun onCoreError(error: CoreError?, details: String): Boolean {
        val emulationActivity = sEmulationActivity.get()
        if (emulationActivity == null) {
            Log.error("[NativeLibrary] EmulationActivity not present")
            return false
        }

        val title: String
        val message: String
        when (error) {
            CoreError.ErrorSystemFiles -> {
                title = emulationActivity.getString(R.string.system_archive_not_found)
                message = emulationActivity.getString(
                    R.string.system_archive_not_found_message,
                    details.ifEmpty { emulationActivity.getString(R.string.system_archive_general) }
                )
            }

            CoreError.ErrorSavestate -> {
                title = emulationActivity.getString(R.string.save_load_error)
                message = details
            }

            CoreError.ErrorUnknown -> {
                title = emulationActivity.getString(R.string.fatal_error)
                message = emulationActivity.getString(R.string.fatal_error_message)
            }

            else -> {
                return true
            }
        }

        // Show the AlertDialog on the main thread.
        emulationActivity.runOnUiThread { onCoreErrorImpl(title, message) }

        // Wait for the lock to notify that it is complete.
        synchronized(coreErrorAlertLock) { coreErrorAlertLock.wait() }

        return coreErrorAlertResult
    }

    @Keep
    @JvmStatic
    fun addNetPlayMessage(type: Int, message: String) {
        val emulationActivity = sEmulationActivity.get()
        if (emulationActivity != null) {
            emulationActivity.addNetPlayMessages(type, message)
        } else {
            NetPlayManager.addNetPlayMessage(type, message)
        }
    }

    @Keep
    @JvmStatic
    fun clearChat() {
        NetPlayManager.clearChat()
    }

    external fun initMultiplayer()

    @Keep
    @JvmStatic
    fun exitEmulationActivity(resultCode: Int) {
        val Success = 0
        val ErrorNotInitialized = 1
        val ErrorGetLoader = 2
        val ErrorSystemFiles = 3
        val ErrorSharedFont = 4
        val ErrorVideoCore = 5
        val ErrorUnknown = 6
        val ErrorLoader = 7

        val captionId: Int
        var descriptionId: Int
        when (resultCode) {
            ErrorVideoCore -> {
                captionId = R.string.loader_error_video_core
                descriptionId = R.string.loader_error_video_core_description
            }

            else -> {
                captionId = R.string.loader_error_encrypted
                descriptionId = R.string.loader_error_encrypted_roms_description
                if (!reloadKeys()) {
                    descriptionId = R.string.loader_error_encrypted_keys_description
                }
            }
        }

        val emulationActivity = sEmulationActivity.get()
        if (emulationActivity == null) {
            Log.warning("[NativeLibrary] EmulationActivity is null, can't exit.")
            return
        }

        val baseDescription = emulationActivity.getString(descriptionId)
        val loadDetail = try {
            getLastLoadError()
        } catch (_: UnsatisfiedLinkError) {
            ""
        }
        val fullDescription = if (loadDetail.isNotBlank()) {
            "$baseDescription<br><br>${TextUtils.htmlEncode(loadDetail)}"
        } else {
            baseDescription
        }

        val builder = EdenMaterialDialog.builder(emulationActivity)
            .setTitle(captionId)
            .setMessage(
                Html.fromHtml(
                    fullDescription,
                    Html.FROM_HTML_MODE_LEGACY
                )
            )
            .setPositiveButton(android.R.string.ok) { _: DialogInterface?, _: Int ->
                emulationActivity.finish()
            }
            .setOnDismissListener { emulationActivity.finish() }
        emulationActivity.runOnUiThread {
            val alert = builder.create()
            alert.show()
            (alert.findViewById<View>(android.R.id.message) as TextView).movementMethod =
                LinkMovementMethod.getInstance()
        }
    }

    fun setEmulationActivity(emulationActivity: EmulationActivity?) {
        Log.debug("[NativeLibrary] Registering EmulationActivity.")
        sEmulationActivity = WeakReference(emulationActivity)
    }

    fun clearEmulationActivity() {
        Log.debug("[NativeLibrary] Unregistering EmulationActivity.")
        sEmulationActivity.clear()
    }

    @Keep
    @JvmStatic
    fun onEmulationStarted() {
        sEmulationActivity.get()!!.onEmulationStarted()
    }

    @Keep
    @JvmStatic
    fun onEmulationStopped(status: Int) {
        sEmulationActivity.get()!!.onEmulationStopped(status)
    }

    @Keep
    @JvmStatic
    fun onProgramChanged(programIndex: Int) {
        sEmulationActivity.get()!!.onProgramChanged(programIndex)
    }

    /**
     * Logs the Yuzu version, Android version and, CPU.
     */
    external fun logDeviceInfo()

    external fun getLastLoadError(): String

    /**
     * Submits inline keyboard text. Called on input for buttons that result text.
     * @param text Text to submit to the inline software keyboard implementation.
     */
    external fun submitInlineKeyboardText(text: String?)

    /**
     * Submits inline keyboard input. Used to indicate keys pressed that are not text.
     * @param key_code Android Key Code associated with the keyboard input.
     */
    external fun submitInlineKeyboardInput(key_code: Int)

    /**
     * Creates a generic user directory if it doesn't exist already
     */
    external fun initializeEmptyUserDirectory()

    /**
     * Gets the launch path for a given applet. It is the caller's responsibility to also
     * set the system's current applet ID before trying to launch the nca given by this function.
     *
     * @param id The applet entry ID
     * @return The applet's launch path
     */
    external fun getAppletLaunchPath(id: Long): String

    /**
     * Sets the system's current applet ID before launching.
     *
     * @param appletId One of the ids in the Service::AM::Applets::AppletId enum
     */
    external fun setCurrentAppletId(appletId: Int)

    /**
     * Launch external URL when Web applet and opens browser
     *
     * @param String URL
     */
    @Keep
    @JvmStatic
    fun openExternalUrl(url: String) {
        WebBrowser.openExternal(url)
    }

    /**
     * Sets the cabinet mode for launching the cabinet applet.
     *
     * @param cabinetMode One of the modes that corresponds to the enum in Service::NFP::CabinetMode
     */
    external fun setCabinetMode(cabinetMode: Int)

    /**
     * Checks whether NAND contents are available and valid.
     *
     * @return 'true' if firmware is available
     */
    external fun isFirmwareAvailable(): Boolean

    /**
     * Gets the firmware version.
     *
     * @return Reported firmware version
     */
    external fun firmwareVersion(): String

    /**
     * Check if a game requires firmware to be playable.
     *
     * @param programId The game's Program ID.
     * @return Whether or not the game requires firmware to be playable.
     */
    external fun gameRequiresFirmware(programId: String): Boolean

    /**
     * Installs keys from the specified path.
     *
     * @param path The path to install keys from.
     * @param ext What extension the keys should have.
     * @return The result code.
     */
    external fun installKeys(path: String, ext: String): Int

    /**
     * @return Whether this GPU can run the Lossless Scaling frame generation shaders,
     *         which are built against the Vulkan memory model.
     */
    external fun supportsFrameGeneration(): Boolean

    /**
     * @return Path the user-supplied Lossless Scaling library is expected at.
     */
    external fun getLosslessDllPath(): String

    /**
     * Parses the installed Lossless Scaling library and checks that every shader the
     * frame generation chain needs is present.
     *
     * @return The result code, matching the losslessDllResults array.
     */
    external fun validateLosslessDll(): Int

    external fun exportNxspack(programId: String, path: String): String

    external fun importNxspack(programId: String, path: String, merge: Boolean): String

    /**
     * Translates the frame generation shaders out of the installed Lossless Scaling library
     * and writes them to the SPIR-V cache. Slow, so call it off the main thread.
     *
     * @return The result code, matching the losslessDllResults array.
     */
    external fun prepareLosslessDll(): Int

    /**
     * Deletes the installed Lossless Scaling library.
     *
     * @return Whether the library is gone after the call.
     */
    external fun removeLosslessDll(): Boolean

    /**
     * Checks the PatchManager for any addons that are available
     *
     * @param path Path to game file. Can be a [Uri].
     * @param programId String representation of a game's program ID
     * @return Array of available patches
     */
    external fun getPatchesForFile(path: String, programId: String): Array<Patch>?

    /**
     * Removes an update for a given [programId]
     * @param programId String representation of a game's program ID
     */
    external fun removeUpdate(programId: String)

    /**
     * Removes all DLC for a  [programId]
     * @param programId String representation of a game's program ID
     */
    external fun removeDLC(programId: String)

    /**
     * Removes a mod installed for a given [programId]
     * @param programId String representation of a game's program ID
     * @param name The name of a mod as given by [getPatchesForFile]. This corresponds with the name
     * of the mod's directory in a game's load folder.
     */
    external fun removeMod(programId: String, name: String)

    /**
     * Verifies all installed content
     * @param callback UI callback for verification progress. Return true in the callback to cancel.
     * @return Array of content that failed verification. Successful if empty.
     */
    external fun verifyInstalledContents(
        callback: (max: Long, progress: Long) -> Boolean
    ): Array<String>

    /**
     * Verifies the contents of a game
     * @param path String path to a game
     * @param callback UI callback for verification progress. Return true in the callback to cancel.
     * @return Int that is meant to be converted to a [GameVerificationResult]
     */
    external fun verifyGameContents(
        path: String,
        callback: (max: Long, progress: Long) -> Boolean
    ): Int

    /**
     * Gets the save location for a specific game
     *
     * @param programId String representation of a game's program ID
     * @return Save data path that may not exist yet
     */
    external fun getSavePath(programId: String): String

    /**
     * Gets the root save directory for the default profile as either
     * /user/save/account/<user id raw string> or /user/save/000...000/<user id>
     *
     * @param future If true, returns the /user/save/account/... directory
     * @return Save data path that may not exist yet
     */
    external fun getDefaultProfileSaveDataRoot(future: Boolean): String

    /**
     * Adds a file to the manual filesystem provider in our EmulationSession instance
     * @param path Path to the file we're adding. Can be a string representation of a [Uri] or
     * a normal path
     */
    external fun addFileToFilesystemProvider(path: String)

    /**
     * Adds a game-folder file to the manual filesystem provider, respecting the internal gate for
     * game-folder external-content mounting.
     */
    external fun addGameFolderFileToFilesystemProvider(path: String)

    /**
     * Clears all files added to the manual filesystem provider in our EmulationSession instance
     */
    external fun clearFilesystemProvider()

    /**
     * Gets the current virtual amiibo state reported by the core.
     *
     * @return Native enum value for the current amiibo state.
     */
    external fun getVirtualAmiiboState(): Int

    /**
     * Loads amiibo data into the currently running emulation session.
     *
     * @param data Raw amiibo file contents.
     * @return Native enum value representing the load result.
     */
    external fun loadAmiibo(data: ByteArray): Int

    /**
     * Disconnects and removes any loaded amiibo tag.
     *
     * @return Native enum value representing the close result.
     */
    external fun closeAmiibo(): Int

    /**
     * Checks if all necessary keys are present for decryption
     */
    external fun areKeysPresent(): Boolean

    /**
     * Updates the device power state to global variables
     */
    external fun updatePowerState(percentage: Int, isCharging: Boolean, hasBattery: Boolean)

    /**
     * Profile manager native calls
     */
    external fun getAllUsers(): Array<String>?
    external fun getUserUsername(uuid: String): String?
    external fun getUserCount(): Long
    external fun canCreateUser(): Boolean
    external fun createUser(uuid: String, username: String): Boolean
    external fun updateUserUsername(uuid: String, username: String): Boolean
    external fun removeUser(uuid: String): Boolean
    external fun getCurrentUser(): String?
    external fun setCurrentUser(uuid: String): Boolean
    external fun getUserImagePath(uuid: String): String?
    external fun saveUserImage(uuid: String, imagePath: String): Boolean
    external fun reloadProfiles()
    external fun getFirmwareAvatarCount(): Int
    external fun getFirmwareAvatarImage(index: Int): ByteArray?
    external fun getDefaultAccountBackupJpeg(): ByteArray
    external fun setThermalThrottle(throttle: Boolean)
    external fun setThermalLevel(level: Int)
    external fun getEmulationTids(): IntArray
    external fun setGameFixesEnabled(enabled: Boolean)
    external fun areGameFixesEnabled(): Boolean

    external fun saveStateSlot(slot: Int, screenshotPath: String): Int
    external fun loadStateSlot(slot: Int): Int
    external fun deleteSaveStateSlot(slot: Int): Boolean
    external fun getSaveStateSlotInfo(slot: Int): Array<String>

    external fun setDepth3DTilt(tiltX: Float, tiltY: Float)

    external fun flushMemoryCaches()
    external fun flushMemoryCachesWithLevel(level: Int)

    external fun getBottleneckTelemetry(): LongArray

    external fun exportCleanBugBundle(titleId: Long, gameVersion: String, outputPath: String): Boolean
    external fun startGameplayRecording(outputPath: String): Boolean
    external fun stopGameplayRecording()
    external fun isGameplayRecording(): Boolean
    external fun setInstantReplayEnabled(enabled: Boolean, windowSec: Int)
    external fun isInstantReplayEnabled(): Boolean
    external fun saveInstantReplayClip(outputPath: String): Boolean
}
