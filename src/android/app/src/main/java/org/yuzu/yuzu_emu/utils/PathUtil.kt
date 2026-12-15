// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.utils

import android.net.Uri
import android.provider.DocumentsContract
import java.io.File
import org.yuzu.yuzu_emu.YuzuApplication

object PathUtil {

    /**
     * Converts a content:// URI from the Storage Access Framework to a real filesystem path.
     */
    fun getPathFromUri(uri: Uri): String? {
        if (uri.scheme == "file") {
            return uri.path
        }
        val docId = try {
            if (DocumentsContract.isDocumentUri(YuzuApplication.appContext, uri)) {
                DocumentsContract.getDocumentId(uri)
            } else if (DocumentsContract.isTreeUri(uri)) {
                DocumentsContract.getTreeDocumentId(uri)
            } else {
                DocumentsContract.getDocumentId(uri)
            }
        } catch (_: Exception) {
            try {
                val path = uri.path ?: ""
                when {
                    path.contains("/document/") -> Uri.decode(path.substringAfter("/document/"))
                    path.contains("/tree/") -> Uri.decode(path.substringAfter("/tree/"))
                    else -> null
                }
            } catch (_: Exception) {
                null
            }
        } ?: return null

        if (docId.startsWith("primary:")) {
            val relativePath = docId.substringAfter(":")
            val primaryStoragePath = android.os.Environment.getExternalStorageDirectory().absolutePath
            return "$primaryStoragePath/$relativePath"
        }

        // external SD cards and other volumes)
        val storageIdString = docId.substringBefore(":")
        val removablePath = getRemovableStoragePath(storageIdString)
        if (removablePath != null) {
            return "$removablePath/${docId.substringAfter(":")}"
        }

        return null
    }

    /**
     * Converts a filesystem path into an initial SAF Document Uri for EXTRA_INITIAL_URI.
     */
    fun getInitialUriForPath(path: String): Uri? {
        try {
            val file = File(path)
            if (!file.exists()) {
                file.mkdirs()
            }
            val primaryPath = android.os.Environment.getExternalStorageDirectory().absolutePath
            val canonical = file.canonicalPath
            if (canonical.startsWith(primaryPath)) {
                val relative = canonical.removePrefix(primaryPath).trimStart('/', '\\')
                val docId = if (relative.isEmpty()) "primary:" else "primary:$relative"
                return DocumentsContract.buildDocumentUri("com.android.externalstorage.documents", docId)
            }
            val storagePrefix = "/storage/"
            if (canonical.startsWith(storagePrefix)) {
                val parts = canonical.removePrefix(storagePrefix).split(File.separatorChar)
                if (parts.isNotEmpty()) {
                    val volumeId = parts[0]
                    if (volumeId != "emulated" && volumeId != "self") {
                        val relative = parts.drop(1).joinToString("/")
                        val docId = if (relative.isEmpty()) "$volumeId:" else "$volumeId:$relative"
                        return DocumentsContract.buildDocumentUri("com.android.externalstorage.documents", docId)
                    }
                }
            }
        } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[PathUtil] ${err.message ?: "error"}") }
        return null
    }

    /**
     * Validates that a path is a valid, writable directory.
     * Creates the directory if it doesn't exist.
     */
    fun validateDirectory(path: String): Boolean {
        val dir = File(path)

        if (!dir.exists()) {
            if (!dir.mkdirs()) {
                return false
            }
        }

        return dir.isDirectory && dir.canWrite()
    }

    /**
     * Copies a directory recursively from source to destination.
     */
    fun copyDirectory(source: File, destination: File, overwrite: Boolean = true): Boolean {
        return try {
            source.copyRecursively(destination, overwrite)
            true
        } catch (_: Exception) {
            false
        }
    }

    /**
     * Checks if a directory has any content.
     */
    fun hasContent(path: String): Boolean {
        val dir = File(path)
        return dir.exists() && dir.listFiles()?.isNotEmpty() == true
    }

    /** The folders of a NAND directory that hold what the user installed and saved. */
    val NAND_CONTENT_FOLDERS = listOf("system", "user")

    enum class CopyResult { COPIED, CANCELLED, FAILED }

    fun directorySize(directory: File): Long =
        directory.walkTopDown().filter { it.isFile }.sumOf { it.length() }

    /** Whether [path] is [parent] or a folder inside it. */
    fun isSameOrInside(path: String, parent: String): Boolean {
        val root = File(parent).canonicalFile
        return generateSequence(File(path).canonicalFile) { it.parentFile }.any { it == root }
    }

    /**
     * Copies the folders called [names] from [sourceRoot] into [destinationRoot].
     */
    fun copyFolders(
        sourceRoot: File,
        destinationRoot: File,
        names: List<String>,
        shouldStop: (copiedBytes: Long) -> Boolean
    ): CopyResult {
        val copy = FolderCopy(shouldStop)
        val copied = try {
            names.all { name ->
                val source = File(sourceRoot, name)
                !source.exists() || copy.copy(source, File(destinationRoot, name))
            }
        } catch (_: Exception) {
            false
        }
        if (copied) {
            return CopyResult.COPIED
        }
        copy.created.asReversed().forEach { it.delete() }
        return if (copy.stopped) CopyResult.CANCELLED else CopyResult.FAILED
    }

    private class FolderCopy(private val shouldStop: (Long) -> Boolean) {
        val created = ArrayList<File>()
        var stopped = false
        private var copiedBytes = 0L
        private val buffer = ByteArray(1024 * 1024)

        fun copy(source: File, destination: File): Boolean {
            if (source.isDirectory) {
                if (!destination.exists()) {
                    if (!destination.mkdirs()) {
                        return false
                    }
                    created.add(destination)
                }
                val children = source.listFiles() ?: return false
                return children.all { copy(it, File(destination, it.name)) }
            }

            if (!destination.exists()) {
                created.add(destination)
            }
            source.inputStream().use { input ->
                destination.outputStream().use { output ->
                    while (true) {
                        val read = input.read(buffer)
                        if (read < 0) {
                            break
                        }
                        output.write(buffer, 0, read)
                        copiedBytes += read
                        if (shouldStop(copiedBytes)) {
                            stopped = true
                            return false
                        }
                    }
                }
            }
            return destination.length() == source.length()
        }
    }


    fun truncatePathForDisplay(path: String, maxLength: Int = 45): String {
        return if (path.length > maxLength) {
            "...${path.takeLast(maxLength - 3)}"
        } else {
            path
        }
    }

    data class StorageRootInfo(
        val label: String,
        val dir: File?,
        val volume: android.os.storage.StorageVolume?,
        val isRemovable: Boolean,
        val canDirectRead: Boolean
    )

    fun getRemovableStoragePath(idString: String): String? {
        val candidates = LinkedHashSet<String>()
        candidates.add("/storage/$idString")
        if (android.os.Build.VERSION.SDK_INT >= android.os.Build.VERSION_CODES.N) {
            runCatching {
                val sm = YuzuApplication.appContext.getSystemService(android.content.Context.STORAGE_SERVICE) as? android.os.storage.StorageManager
                sm?.storageVolumes?.forEach { vol ->
                    if (android.os.Build.VERSION.SDK_INT >= android.os.Build.VERSION_CODES.R) {
                        val dir = vol.directory
                        val uuid = vol.uuid
                        if (dir != null && (uuid.equals(idString, ignoreCase = true) || dir.name.equals(idString, ignoreCase = true))) {
                            candidates.add(dir.absolutePath)
                        }
                    }
                }
            }
        }
        runCatching {
            YuzuApplication.appContext.getExternalFilesDirs(null).forEach { extDir ->
                val abs = extDir?.absolutePath ?: return@forEach
                val idx = abs.indexOf("/Android/data/")
                if (idx > 0) {
                    val root = abs.substring(0, idx)
                    if (root.endsWith("/$idString", ignoreCase = true)) {
                        candidates.add(root)
                    }
                }
            }
        }
        candidates.add("/mnt/media_rw/$idString")
        for (mountPath in candidates) {
            val f = File(mountPath)
            if (f.exists() && f.isDirectory && f.canRead() && runCatching { f.listFiles() != null }.getOrDefault(false)) {
                return f.absolutePath
            }
        }
        for (mountPath in candidates) {
            val f = File(mountPath)
            if (f.exists() && f.isDirectory) {
                return f.absolutePath
            }
        }
        return null
    }

    fun getAllMountedStorageRoots(context: android.content.Context): List<StorageRootInfo> {
        val result = ArrayList<StorageRootInfo>()
        val seenPaths = LinkedHashSet<String>()
        val seenUuids = LinkedHashSet<String>()
        val primary = android.os.Environment.getExternalStorageDirectory()
        seenPaths.add(primary.absolutePath)
        result.add(
            StorageRootInfo(
                label = "",
                dir = primary,
                volume = null,
                isRemovable = false,
                canDirectRead = primary.canRead()
            )
        )

        fun isReadableDir(dir: File?): Boolean =
            dir != null && dir.exists() && dir.isDirectory && dir.canRead() &&
                runCatching { dir.listFiles() != null }.getOrDefault(false)

        if (android.os.Build.VERSION.SDK_INT >= android.os.Build.VERSION_CODES.N) {
            runCatching {
                val sm = context.getSystemService(android.content.Context.STORAGE_SERVICE) as? android.os.storage.StorageManager
                sm?.storageVolumes?.forEach { vol ->
                    if (vol.isPrimary) return@forEach
                    if (vol.state != android.os.Environment.MEDIA_MOUNTED && vol.state != android.os.Environment.MEDIA_MOUNTED_READ_ONLY) {
                        return@forEach
                    }
                    var dir: File? = null
                    if (android.os.Build.VERSION.SDK_INT >= android.os.Build.VERSION_CODES.R) {
                        dir = vol.directory
                    }
                    val uuid = vol.uuid ?: dir?.name
                    if (dir == null && !uuid.isNullOrEmpty()) {
                        getRemovableStoragePath(uuid)?.let { dir = File(it) }
                    }
                    val canRead = isReadableDir(dir)
                    val desc = runCatching { vol.getDescription(context) }.getOrNull().orEmpty()
                    val label = desc.ifBlank { uuid ?: "USB / SD" }
                    if (!uuid.isNullOrEmpty()) seenUuids.add(uuid.lowercase())
                    dir?.let { seenPaths.add(it.absolutePath) }
                    result.add(StorageRootInfo(label, dir, vol, vol.isRemovable, canRead))
                }
            }
        }

        runCatching {
            context.getExternalFilesDirs(null).forEach { extDir ->
                val abs = extDir?.absolutePath ?: return@forEach
                val idx = abs.indexOf("/Android/data/")
                if (idx > 0) {
                    val root = File(abs.substring(0, idx))
                    if (!seenPaths.contains(root.absolutePath) && !seenUuids.contains(root.name.lowercase()) && isReadableDir(root)) {
                        seenPaths.add(root.absolutePath)
                        seenUuids.add(root.name.lowercase())
                        result.add(StorageRootInfo(root.name, root, null, true, true))
                    }
                }
            }
        }

        for (scanRoot in listOf("/storage", "/mnt/media_rw")) {
            runCatching {
                File(scanRoot).listFiles()?.forEach { vol ->
                    val name = vol.name
                    if (name == "emulated" || name == "self" || name.startsWith(".")) return@forEach
                    if (!seenPaths.contains(vol.absolutePath) && !seenUuids.contains(name.lowercase()) && isReadableDir(vol)) {
                        seenPaths.add(vol.absolutePath)
                        seenUuids.add(name.lowercase())
                        result.add(StorageRootInfo(name, vol, null, true, true))
                    }
                }
            }
        }
        return result
    }
}
