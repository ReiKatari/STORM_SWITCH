// SPDX-FileCopyrightText: Copyright 2025 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: 2023 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

package org.yuzu.yuzu_emu.utils

import android.database.Cursor
import android.net.Uri
import android.os.Build
import android.os.Environment
import android.os.ParcelFileDescriptor
import android.provider.DocumentsContract
import androidx.documentfile.provider.DocumentFile
import java.io.BufferedInputStream
import java.io.File
import java.io.IOException
import java.io.InputStream
import java.net.URLDecoder
import java.util.zip.ZipEntry
import java.util.zip.ZipInputStream
import org.yuzu.yuzu_emu.YuzuApplication
import org.yuzu.yuzu_emu.features.DocumentProvider
import org.yuzu.yuzu_emu.model.MinimalDocumentFile
import org.yuzu.yuzu_emu.model.TaskState
import java.io.BufferedOutputStream
import java.io.OutputStream
import java.lang.NullPointerException
import java.nio.charset.StandardCharsets
import java.util.zip.Deflater
import java.util.zip.ZipOutputStream
import kotlin.IllegalStateException
import androidx.core.net.toUri

object FileUtil {
    class StormOpenDocumentTree : androidx.activity.result.contract.ActivityResultContracts.OpenDocumentTree() {
        override fun createIntent(context: android.content.Context, input: Uri?): android.content.Intent {
            val intent = super.createIntent(context, input)
            intent.putExtra("android.content.extra.SHOW_ADVANCED", true)
            intent.putExtra("android.content.extra.FANCY", true)
            intent.addFlags(
                android.content.Intent.FLAG_GRANT_READ_URI_PERMISSION or
                    android.content.Intent.FLAG_GRANT_WRITE_URI_PERMISSION or
                    android.content.Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION or
                    android.content.Intent.FLAG_GRANT_PREFIX_URI_PERMISSION
            )
            return intent
        }
    }

    private fun rawPathToSafDocId(rawPath: String): String? {
        val primaryPrefix = android.os.Environment.getExternalStorageDirectory().absolutePath.trimEnd('/') + "/"
        if (rawPath.startsWith(primaryPrefix)) {
            val rel = rawPath.removePrefix(primaryPrefix).trimStart('/')
            return if (rel.isEmpty()) "primary:" else "primary:$rel"
        }
        if (rawPath.startsWith("/storage/emulated/0/")) {
            val rel = rawPath.removePrefix("/storage/emulated/0/").trimStart('/')
            return if (rel.isEmpty()) "primary:" else "primary:$rel"
        }
        if (rawPath.startsWith("/sdcard/")) {
            val rel = rawPath.removePrefix("/sdcard/").trimStart('/')
            return if (rel.isEmpty()) "primary:" else "primary:$rel"
        }
        for (prefix in listOf("/storage/", "/mnt/media_rw/")) {
            if (rawPath.startsWith(prefix)) {
                val rest = rawPath.removePrefix(prefix)
                val slash = rest.indexOf('/')
                val vol = if (slash >= 0) rest.substring(0, slash) else rest
                if (vol.isNotEmpty() && vol != "emulated" && vol != "self") {
                    val rel = if (slash >= 0) rest.substring(slash + 1).trimStart('/') else ""
                    return if (rel.isEmpty()) "$vol:" else "$vol:$rel"
                }
            }
        }
        return null
    }
    const val PATH_TREE = "tree"
    const val DECODE_METHOD = "UTF-8"
    const val APPLICATION_OCTET_STREAM = "application/octet-stream"
    const val TEXT_PLAIN = "text/plain"

    private val context get() = YuzuApplication.appContext

    private fun canUseDirectFileAccess(): Boolean =
        Build.VERSION.SDK_INT < Build.VERSION_CODES.R || Environment.isExternalStorageManager()

    /**
     * Create a file from directory with filename.
     * @param context Application context
     * @param directory parent path for file.
     * @param filename file display name.
     * @return boolean
     */
    fun createFile(directory: String?, filename: String): DocumentFile? {
        var decodedFilename = filename
        try {
            val directoryUri = Uri.parse(directory)
            val parent = DocumentFile.fromTreeUri(context, directoryUri) ?: return null
            decodedFilename = URLDecoder.decode(decodedFilename, DECODE_METHOD)
            var mimeType = APPLICATION_OCTET_STREAM
            if (decodedFilename.endsWith(".txt")) {
                mimeType = TEXT_PLAIN
            }
            val exists = parent.findFile(decodedFilename)
            return exists ?: parent.createFile(mimeType, decodedFilename)
        } catch (e: Exception) {
            Log.error("[FileUtil]: Cannot create file, error: " + e.message)
        }
        return null
    }

    /**
     * Create a directory from directory with filename.
     * @param directory parent path for directory.
     * @param directoryName directory display name.
     * @return boolean
     */
    fun createDir(directory: String?, directoryName: String?): DocumentFile? {
        var decodedDirectoryName = directoryName
        try {
            val directoryUri = Uri.parse(directory)
            val parent = DocumentFile.fromTreeUri(context, directoryUri) ?: return null
            decodedDirectoryName = URLDecoder.decode(decodedDirectoryName, DECODE_METHOD)
            val isExist = parent.findFile(decodedDirectoryName)
            return isExist ?: parent.createDirectory(decodedDirectoryName)
        } catch (e: Exception) {
            Log.error("[FileUtil]: Cannot create file, error: " + e.message)
        }
        return null
    }

    /**
     * Open content uri and return file descriptor to JNI.
     * @param path Native content uri path
     * @param openMode will be one of "r", "r", "rw", "wa", "rwa"
     * @return file descriptor
     */
    @JvmStatic

    private fun openRawPathViaSafTree(rawPath: String, openMode: String?): Int {
        try {
            if (rawPath.startsWith("content://") && !isSafUriReadable(Uri.parse(rawPath))) {
                Log.warning("[FileUtil]: Skipping stale or unpermitted SAF URI: $rawPath")
                return -1
            }
            val docId = rawPathToSafDocId(rawPath) ?: return -1

            val resolver = context.contentResolver
            val perms = resolver.persistedUriPermissions
            val extPerms = perms.filter {
                it.uri.authority == "com.android.externalstorage.documents" && it.isReadPermission
            }
            val mode = openMode ?: "r"

            for (p in extPerms) {
                try {
                    val treeUri = p.uri
                    val docUri = DocumentsContract.buildDocumentUriUsingTree(treeUri, docId)
                    val pfd = resolver.openFileDescriptor(docUri, mode)
                    if (pfd != null) {
                        return pfd.detachFd()
                    }
                } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[FileUtil] ${err.message ?: "error"}") }
            }
        } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[FileUtil] ${err.message ?: "error"}") }
        return -1
    }

    private fun existsRawPathViaSafTree(rawPath: String): Boolean {
        try {
            if (rawPath.startsWith("content://") && !isSafUriReadable(Uri.parse(rawPath))) {
                Log.warning("[FileUtil]: Skipping stale or unpermitted SAF URI: $rawPath")
                return false
            }
            val docId = rawPathToSafDocId(rawPath) ?: return false

            val resolver = context.contentResolver
            val perms = resolver.persistedUriPermissions
            val extPerms = perms.filter {
                it.uri.authority == "com.android.externalstorage.documents" && it.isReadPermission
            }
            val columns = arrayOf(DocumentsContract.Document.COLUMN_DOCUMENT_ID)

            for (p in extPerms) {
                var c: Cursor? = null
                try {
                    val treeUri = p.uri
                    val docUri = DocumentsContract.buildDocumentUriUsingTree(treeUri, docId)
                    c = resolver.query(docUri, columns, null, null, null)
                    if (c != null && c.count > 0) {
                        return true
                    }
                } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[FileUtil] ${err.message ?: "error"}")
                } finally {
                    closeQuietly(c)
                }
            }
        } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[FileUtil] ${err.message ?: "error"}") }
        return false
    }

    private fun getFileSizeRawPathViaSafTree(rawPath: String): Long {
        try {
            if (rawPath.startsWith("content://") && !isSafUriReadable(Uri.parse(rawPath))) {
                Log.warning("[FileUtil]: Skipping stale or unpermitted SAF URI: $rawPath")
                return 0L
            }
            val docId = rawPathToSafDocId(rawPath) ?: return 0L

            val resolver = context.contentResolver
            val perms = resolver.persistedUriPermissions
            val extPerms = perms.filter {
                it.uri.authority == "com.android.externalstorage.documents" && it.isReadPermission
            }
            val columns = arrayOf(DocumentsContract.Document.COLUMN_SIZE)

            for (p in extPerms) {
                var c: Cursor? = null
                try {
                    val treeUri = p.uri
                    val docUri = DocumentsContract.buildDocumentUriUsingTree(treeUri, docId)
                    c = resolver.query(docUri, columns, null, null, null)
                    if (c != null && c.moveToNext()) {
                        return c.getLong(0)
                    }
                } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[FileUtil] ${err.message ?: "error"}")
                } finally {
                    closeQuietly(c)
                }
            }
        } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[FileUtil] ${err.message ?: "error"}") }
        return 0L
    }

    @JvmStatic
    fun openContentUri(path: String?, openMode: String?): Int {
        try {
            if (path.isNullOrEmpty()) return -1
            if (path.startsWith("/") || path.startsWith("file://")) {
                val cleanPath = if (path.startsWith("file://")) (Uri.parse(path).path ?: Uri.decode(path.substring(7))) else path
                val f = File(cleanPath)
                if (f.exists() && f.canRead()) {
                    try {
                        val mode = when (openMode) {
                            "rw", "rwa", "wa" -> ParcelFileDescriptor.MODE_READ_WRITE
                            else -> ParcelFileDescriptor.MODE_READ_ONLY
                        }
                        return ParcelFileDescriptor.open(f, mode).detachFd()
                    } catch (_: SecurityException) {
                        // Fallback to SAF tree below
                    }
                }

                // Direct file access failed under Scoped Storage!
                // Resolve via persistedUriPermissions (com.android.externalstorage.documents)
                val safFd = openRawPathViaSafTree(cleanPath, openMode)
                if (safFd >= 0) {
                    return safFd
                }
                val decoded = runCatching { Uri.decode(cleanPath) }.getOrDefault(cleanPath)
                if (decoded != cleanPath) {
                    val decodedSafFd = openRawPathViaSafTree(decoded, openMode)
                    if (decodedSafFd >= 0) return decodedSafFd
                }
            }
            val uri = Uri.parse(path)
            val mode = openMode ?: "r"
            val parcelFileDescriptor = context.contentResolver.openFileDescriptor(uri, mode)
            if (parcelFileDescriptor == null) {
                Log.error("[FileUtil]: Cannot get the file descriptor from uri: $path")
                return -1
            }
            val fileDescriptor = parcelFileDescriptor.detachFd()
            parcelFileDescriptor.close()
            return fileDescriptor
        } catch (e: Exception) {
            Log.error("[FileUtil]: Cannot open content uri, error: " + e.message)
            return -1
        }
    }

    private val LIST_FILES_PROJECTION = arrayOf(
        DocumentsContract.Document.COLUMN_DOCUMENT_ID,
        DocumentsContract.Document.COLUMN_DISPLAY_NAME,
        DocumentsContract.Document.COLUMN_MIME_TYPE,
        DocumentsContract.Document.COLUMN_LAST_MODIFIED,
        DocumentsContract.Document.COLUMN_SIZE
    )

    /**
     * Reference:  https://stackoverflow.com/questions/42186820/documentfile-is-very-slow
     * Lists directory children in a single SAF ContentResolver query (or direct POSIX read)
     * with only the required columns. Returns null if the directory is invalid or unreadable,
     * allowing callers to validate and list in one pass without a separate isTreeUriValid query.
     */
    fun isSafUriReadable(uri: Uri): Boolean {
        if (uri.scheme != "content") {
            return true
        }
        if (canUseDirectFileAccess()) {
            val realPath = PathUtil.getPathFromUri(uri)
            if (!realPath.isNullOrEmpty()) {
                val f = File(realPath)
                if (f.exists() && f.canRead()) {
                    return true
                }
            }
        }
        return try {
            if (context.checkUriPermission(
                    uri,
                    android.os.Process.myPid(),
                    android.os.Process.myUid(),
                    android.content.Intent.FLAG_GRANT_READ_URI_PERMISSION
                ) == android.content.pm.PackageManager.PERMISSION_GRANTED
            ) {
                return true
            }
            val persisted = context.contentResolver.persistedUriPermissions
            val uriStr = uri.toString()
            persisted.any { perm ->
                perm.isReadPermission && (
                    perm.uri == uri ||
                        uriStr.startsWith(perm.uri.toString())
                    )
            }
        } catch (_: Exception) {
            false
        }
    }

    fun listFilesOrNull(uri: Uri): Array<MinimalDocumentFile>? {
        if (uri.scheme == "file" || !uri.toString().startsWith("content://")) {
            val rawPath = if (uri.scheme == "file") uri.path ?: "" else uri.toString()
            var file = File(rawPath)
            if (!file.exists()) {
                val decoded = try { Uri.decode(rawPath) } catch (_: Exception) { rawPath }
                file = File(decoded)
            }
            if (!file.exists() || !file.isDirectory || !file.canRead()) {
                return null
            }
            val entries = runCatching { file.listFiles() }.getOrNull() ?: return null
            val results = ArrayList<MinimalDocumentFile>(entries.size)
            for (f in entries) {
                val isDir = f.isDirectory
                val mime = if (isDir) DocumentsContract.Document.MIME_TYPE_DIR else APPLICATION_OCTET_STREAM
                results.add(
                    MinimalDocumentFile(
                        filename = f.name,
                        mimeType = mime,
                        uri = Uri.fromFile(f),
                        lastModified = f.lastModified(),
                        fileSize = if (isDir) 0L else f.length()
                    )
                )
            }
            return results.toTypedArray()
        }

        if (canUseDirectFileAccess()) {
            val realPath = PathUtil.getPathFromUri(uri)
            if (realPath != null) {
                val file = File(realPath)
                if (file.exists() && file.isDirectory && file.canRead()) {
                    val directEntries = runCatching { file.listFiles() }.getOrNull()
                    if (directEntries != null) {
                        val results = ArrayList<MinimalDocumentFile>(directEntries.size)
                        var cachedRootTree: Uri? = null
                        var rootTreeResolved = false
                        for (f in directEntries) {
                            val isDir = f.isDirectory
                            val mime = if (isDir) DocumentsContract.Document.MIME_TYPE_DIR else APPLICATION_OCTET_STREAM
                            // Prefer direct POSIX file:// URIs when readable for native full-speed kernel I/O on MicroSD/USB
                            val childUri = if (f.canRead()) {
                                Uri.fromFile(f)
                            } else {
                                val docId = rawPathToSafDocId(f.absolutePath)
                                if (uri.scheme == "content" && docId != null) {
                                    if (!rootTreeResolved) {
                                        rootTreeResolved = true
                                        cachedRootTree = runCatching {
                                            DocumentsContract.buildTreeDocumentUri(
                                                uri.authority,
                                                DocumentsContract.getTreeDocumentId(uri)
                                            )
                                        }.getOrNull()
                                    }
                                    val rootTree = cachedRootTree
                                    if (rootTree != null) {
                                        runCatching {
                                            DocumentsContract.buildDocumentUriUsingTree(rootTree, docId)
                                        }.getOrDefault(Uri.fromFile(f))
                                    } else {
                                        Uri.fromFile(f)
                                    }
                                } else {
                                    Uri.fromFile(f)
                                }
                            }
                            results.add(
                                MinimalDocumentFile(
                                    filename = f.name,
                                    mimeType = mime,
                                    uri = childUri,
                                    lastModified = f.lastModified(),
                                    fileSize = if (isDir) 0L else f.length()
                                )
                            )
                        }
                        return results.toTypedArray()
                    }
                }
            }
        }

        if (!isSafUriReadable(uri)) {
            Log.warning("[FileUtil]: Skipping stale or unpermitted SAF URI: $uri")
            return null
        }

        val resolver = context.contentResolver
        val results = ArrayList<MinimalDocumentFile>()
        var c: Cursor? = null
        var querySucceeded = false
        try {
            val treeDocId = try { DocumentsContract.getTreeDocumentId(uri) } catch (_: Exception) { "" }
            val treeUri = if (treeDocId.isNotEmpty()) {
                DocumentsContract.buildTreeDocumentUri(uri.authority, treeDocId)
            } else {
                uri
            }
            val docId: String = if (isRootTreeUri(uri)) {
                treeDocId.ifEmpty { DocumentsContract.getDocumentId(uri) }
            } else {
                DocumentsContract.getDocumentId(uri)
            }
            val childrenUri = DocumentsContract.buildChildDocumentsUriUsingTree(treeUri, docId)
            c = resolver.query(childrenUri, LIST_FILES_PROJECTION, null, null, null)
            if (c != null) {
                querySucceeded = true
                val docIdCol = c.getColumnIndex(DocumentsContract.Document.COLUMN_DOCUMENT_ID)
                val nameCol = c.getColumnIndex(DocumentsContract.Document.COLUMN_DISPLAY_NAME)
                val mimeCol = c.getColumnIndex(DocumentsContract.Document.COLUMN_MIME_TYPE)
                val lastModCol = c.getColumnIndex(DocumentsContract.Document.COLUMN_LAST_MODIFIED)
                val sizeCol = c.getColumnIndex(DocumentsContract.Document.COLUMN_SIZE)

                while (c.moveToNext()) {
                    val documentId = (if (docIdCol >= 0) c.getString(docIdCol) else c.getString(0)) ?: continue
                    val documentName = (if (nameCol >= 0) c.getString(nameCol) else c.getString(1)) ?: ""
                    val documentMimeType = (if (mimeCol >= 0) c.getString(mimeCol) else c.getString(2)) ?: ""
                    val lastModified = if (lastModCol >= 0 && !c.isNull(lastModCol)) c.getLong(lastModCol) else 0L
                    val fileSize = if (sizeCol >= 0 && !c.isNull(sizeCol)) c.getLong(sizeCol) else 0L
                    val documentUri = DocumentsContract.buildDocumentUriUsingTree(treeUri, documentId)
                    results.add(
                        MinimalDocumentFile(
                            filename = documentName,
                            mimeType = documentMimeType,
                            uri = documentUri,
                            lastModified = lastModified,
                            fileSize = fileSize
                        )
                    )
                }
            }
        } catch (e: Exception) {
            Log.error("[FileUtil]: Cannot list file error: " + e.message)
        } finally {
            closeQuietly(c)
        }

        if (querySucceeded) {
            return results.toTypedArray()
        }

        // Fallback to DocumentFile only when the direct buildChildDocumentsUriUsingTree query failed
        try {
            if (DocumentsContract.isTreeUri(uri)) {
                val treeDoc = DocumentFile.fromTreeUri(context, uri)
                if (treeDoc != null && treeDoc.isDirectory && treeDoc.canRead()) {
                    treeDoc.listFiles().forEach { doc ->
                        val name = doc.name ?: ""
                        val mime = doc.type ?: if (doc.isDirectory) DocumentsContract.Document.MIME_TYPE_DIR else ""
                        results.add(
                            MinimalDocumentFile(
                                filename = name,
                                mimeType = mime,
                                uri = doc.uri,
                                lastModified = doc.lastModified(),
                                fileSize = doc.length()
                            )
                        )
                    }
                    return results.toTypedArray()
                }
            }
        } catch (e: Exception) {
            Log.error("[FileUtil]: DocumentFile fallback failed: " + e.message)
        }

        return null
    }

    /**
     * Reference:  https://stackoverflow.com/questions/42186820/documentfile-is-very-slow
     * This function will be faster than DocumentFile.listFiles
     * @param uri Directory uri.
     * @return CheapDocument lists.
     */
    fun listFiles(uri: Uri): Array<MinimalDocumentFile> = listFilesOrNull(uri) ?: emptyArray()

    /**
     * Check whether given path exists.
     * @param path Native content uri path
     * @return bool
     */
    fun exists(path: String?, suppressLog: Boolean = false): Boolean {
        if (path.isNullOrEmpty()) return false
        if (path.startsWith("/") || path.startsWith("file://")) {
            val clean = if (path.startsWith("file://")) {
                Uri.parse(path).path ?: Uri.decode(path.substring(7))
            } else {
                path
            }
            val f = File(clean)
            if (f.exists() && f.canRead()) return true
            val decoded = runCatching { Uri.decode(clean) }.getOrDefault(clean)
            val fDecoded = File(decoded)
            if (fDecoded.exists() && fDecoded.canRead()) return true

            // Scoped storage fallback via persistedUriPermissions
            if (existsRawPathViaSafTree(clean) || (decoded != clean && existsRawPathViaSafTree(decoded))) {
                return true
            }
        }
        var c: Cursor? = null
        try {
            val mUri = Uri.parse(path)
            val columns = arrayOf(DocumentsContract.Document.COLUMN_DOCUMENT_ID)
            c = context.contentResolver.query(mUri, columns, null, null, null)
            return c != null && c.count > 0
        } catch (e: Exception) {
            if (!suppressLog) {
                Log.info("[FileUtil] Cannot find file from given path, error: " + e.message)
            }
        } finally {
            closeQuietly(c)
        }
        return false
    }

    /**
     * Check whether given path is a directory
     * @param path content uri path
     * @return bool
     */
    fun isDirectory(path: String): Boolean {
        if (path.startsWith("/") || path.startsWith("file://")) {
            val clean = if (path.startsWith("file://")) (Uri.parse(path).path ?: Uri.decode(path.substring(7))) else path
            return File(clean).isDirectory
        }
        val mUri = Uri.parse(path)
        if (mUri.scheme == "content" && !isSafUriReadable(mUri)) {
            Log.warning("[FileUtil]: Skipping stale or unpermitted SAF URI: $mUri")
            return false
        }

        val resolver = context.contentResolver
        val columns = arrayOf(
            DocumentsContract.Document.COLUMN_MIME_TYPE
        )
        var isDirectory = false
        var c: Cursor? = null
        try {
            c = resolver.query(mUri, columns, null, null, null)
            if (c != null && c.moveToNext()) {
                val mimeType = c.getString(0)
                isDirectory = mimeType == DocumentsContract.Document.MIME_TYPE_DIR
            }
        } catch (e: Exception) {
            Log.error("[FileUtil]: Cannot list files, error: " + e.message)
        } finally {
            closeQuietly(c)
        }
        return isDirectory
    }

    /**
     * Get file display name from given path
     * @param uri content uri
     * @return String display name
     */
    fun getFilename(uri: Uri): String {
        if (uri.scheme == "file" || uri.scheme == null || !uri.toString().startsWith("content://")) {
            val p = uri.path ?: uri.toString()
            return File(p).name
        }

        val resolver = YuzuApplication.appContext.contentResolver
        val columns = arrayOf(
            DocumentsContract.Document.COLUMN_DISPLAY_NAME
        )
        var filename = ""
        var c: Cursor? = null
        try {
            c = resolver.query(uri, columns, null, null, null)
            if (c != null && c.moveToNext()) {
                filename = c.getString(0)
            }
        } catch (e: Exception) {
            Log.error("[FileUtil]: Cannot get filename, error: " + e.message)
        } finally {
            closeQuietly(c)
        }
        if (filename.isEmpty() && canUseDirectFileAccess()) {
            val real = PathUtil.getPathFromUri(uri)
            if (real != null) {
                filename = File(real).name
            }
        }
        return filename
    }

    fun getFilesName(path: String): Array<String> {
        val uri = Uri.parse(path)
        val files: MutableList<String> = ArrayList()
        for (file in listFiles(uri)) {
            files.add(file.filename)
        }
        return files.toTypedArray()
    }

    /**
     * Get file size from given path.
     * @param path content uri path
     * @return long file size
     */
    @JvmStatic
    fun getFileSize(path: String): Long {
        if (path.startsWith("/") || path.startsWith("file://")) {
            val clean = if (path.startsWith("file://")) (Uri.parse(path).path ?: Uri.decode(path.substring(7))) else path
            val f = File(clean)
            if (f.exists() && f.canRead() && f.length() > 0L) {
                return f.length()
            }
            val safSize = getFileSizeRawPathViaSafTree(clean)
            if (safSize > 0L) return safSize
            return f.length()
        }
        val mUri = path.toUri()
        if (mUri.scheme == "content" && !isSafUriReadable(mUri)) {
            Log.warning("[FileUtil]: Skipping stale or unpermitted SAF URI: $mUri")
            return 0L
        }

        val resolver = context.contentResolver
        val columns = arrayOf(
            DocumentsContract.Document.COLUMN_SIZE
        )
        var size: Long = 0
        var c: Cursor? = null
        try {
            c = resolver.query(mUri, columns, null, null, null)
            if (c != null && c.moveToNext()) {
                size = c.getLong(0)
            }
        } catch (e: Exception) {
            Log.error("[FileUtil]: Cannot get file size, error: " + e.message)
        } finally {
            closeQuietly(c)
        }
        return size
    }

    /**
     * Creates an input stream with a given [Uri] and copies its data to the given path. This will
     * overwrite any pre-existing files.
     *
     * @param sourceUri The [Uri] to copy data from
     * @param destinationParentPath Destination directory
     * @param destinationFilename Optionally renames the file once copied
     */
    fun copyUriToInternalStorage(
        sourceUri: Uri,
        destinationParentPath: String,
        destinationFilename: String = ""
    ): File? {
        return try {
            val cleanName = if (destinationFilename.isNotEmpty()) {
                destinationFilename.removePrefix("/")
            } else {
                getFilename(sourceUri).removePrefix("/")
            }
            val inputStream = if (sourceUri.scheme == "file") {
                File(sourceUri.path ?: return null).inputStream()
            } else {
                context.contentResolver.openInputStream(sourceUri) ?: return null
            }

            val parentDir = File(destinationParentPath).apply { mkdirs() }
            val destinationFile = File(parentDir, cleanName)
            if (destinationFile.exists()) {
                destinationFile.delete()
            }

            destinationFile.outputStream().use { fos ->
                inputStream.use { it.copyTo(fos) }
            }
            destinationFile
        } catch (e: Exception) {
            Log.error("[FileUtil] Failed to copy URI to internal storage: ${e.message}")
            null
        }
    }

    /**
     * Copies a file from internal appdata storage to an external Uri.
     */
    fun copyToExternalStorage(
        sourcePath: String,
        destUri: Uri,
        progressCallback: (max: Long, progress: Long) -> Boolean = { _, _ -> false }
    ): TaskState {
        try {
            val totalBytes = getFileSize(sourcePath)
            var progressBytes = 0L
            val inputStream = getInputStream(sourcePath)
            BufferedInputStream(inputStream).use { bis ->
                context.contentResolver.openOutputStream(destUri, "wt")?.use { outputStream ->
                    val buffer = ByteArray(1024 * 4)
                    var len: Int
                    while (bis.read(buffer).also { len = it } != -1) {
                        if (progressCallback.invoke(totalBytes, progressBytes)) {
                            return TaskState.Cancelled
                        }
                        outputStream.write(buffer, 0, len)
                        progressBytes += len
                    }
                    outputStream.flush()
                } ?: return TaskState.Failed
            }
        } catch (e: Exception) {
            Log.error("[FileUtil] Failed exporting file - ${e.message}")
            return TaskState.Failed
        }
        return TaskState.Completed
    }

    /**
     * Extracts the given zip file into the given directory.
     * @param path String representation of a [Uri] or a typical path delimited by '/'
     * @param destDir Location to unzip the contents of [path] into
     * @param progressCallback Lambda that is called with the total number of files and the current
     * progress through the process. Stops execution as soon as possible if this returns true.
     */
    @Throws(SecurityException::class)
    fun unzipToInternalStorage(
        path: String,
        destDir: File,
        progressCallback: (max: Long, progress: Long) -> Boolean = { _, _ -> false }
    ) {
        var totalEntries = 0L
        var commonPrefix: String? = null
        val subfolderNames = setOf("config", "keys", "nand", "sdmc", "load", "cheats", "amiibo", "gpu_drivers", "profiles")
        ZipInputStream(getInputStream(path)).use { zis ->
            var tempEntry = zis.nextEntry
            while (tempEntry != null) {
                val clean = tempEntry.name.trim().replace('\\', '/')
                for (sub in subfolderNames) {
                    val idx = clean.indexOf("/$sub/")
                    if (idx > 0 && (commonPrefix == null || idx < commonPrefix!!.length)) {
                        commonPrefix = clean.substring(0, idx + 1)
                    }
                }
                tempEntry = zis.nextEntry
                totalEntries++
            }
        }

        var progress = 0L
        ZipInputStream(getInputStream(path)).use { zis ->
            var entry: ZipEntry? = zis.nextEntry
            while (entry != null) {
                if (progressCallback.invoke(totalEntries, progress)) {
                    return@use
                }

                var cleanName = entry.name.replace('\\', '/')
                if (commonPrefix != null && cleanName.startsWith(commonPrefix!!)) {
                    cleanName = cleanName.removePrefix(commonPrefix!!)
                }
                cleanName = cleanName.trimStart('/')
                if (cleanName.isEmpty()) {
                    entry = zis.nextEntry
                    progress++
                    continue
                }

                val newFile = File(destDir, cleanName)
                val destinationDirectory = if (entry.isDirectory) newFile else newFile.parentFile

                if (!newFile.canonicalPath.startsWith(destDir.canonicalPath + File.separator)) {
                    throw SecurityException("Zip file attempted path traversal! ${entry.name}")
                }

                if (!destinationDirectory.isDirectory && !destinationDirectory.mkdirs()) {
                    throw IOException("Failed to create directory $destinationDirectory")
                }

                if (!entry.isDirectory) {
                    newFile.outputStream().use { fos -> zis.copyTo(fos) }
                }
                entry = zis.nextEntry
                progress++
            }
        }
    }

    /**
     * Creates a zip file from a directory within internal storage
     * @param inputFile File representation of the item that will be zipped
     * @param rootDir Directory containing the inputFile
     * @param outputStream Stream where the zip file will be output
     * @param progressCallback Lambda that is called with the total number of files and the current
     * progress through the process. Stops execution as soon as possible if this returns true.
     * @param compression Disables compression if true
     */
    fun zipFromInternalStorage(
        inputFile: File,
        rootDir: String,
        outputStream: BufferedOutputStream,
        progressCallback: (max: Long, progress: Long) -> Boolean = { _, _ -> false },
        compression: Boolean = true
    ): TaskState {
        try {
            ZipOutputStream(outputStream).use { zos ->
                if (!compression) {
                    zos.setMethod(ZipOutputStream.DEFLATED)
                    zos.setLevel(Deflater.NO_COMPRESSION)
                }

                var count = 0L
                val totalFiles = inputFile.walkTopDown().count().toLong()
                inputFile.walkTopDown().forEach { file ->
                    if (progressCallback.invoke(totalFiles, count)) {
                        return TaskState.Cancelled
                    }

                    if (!file.isDirectory) {
                        val entryName =
                            file.absolutePath.removePrefix(rootDir).removePrefix("/")
                        val entry = ZipEntry(entryName)
                        zos.putNextEntry(entry)
                        if (file.isFile) {
                            file.inputStream().use { fis -> fis.copyTo(zos) }
                        }
                        count++
                    }
                }
            }
        } catch (e: Exception) {
            Log.error("[FileUtil] Failed creating zip file - ${e.message}")
            return TaskState.Failed
        }
        return TaskState.Completed
    }

    /**
     * Helper function that copies the contents of a DocumentFile folder into a [File]
     * @param file [File] representation of the folder to copy into
     * @param progressCallback Lambda that is called with the total number of files and the current
     * progress through the process. Stops execution as soon as possible if this returns true.
     * @throws IllegalStateException Fails when trying to copy a folder into a file and vice versa
     */
    fun DocumentFile.copyFilesTo(
        file: File,
        progressCallback: (max: Long, progress: Long) -> Boolean = { _, _ -> false }
    ) {
        file.mkdirs()
        if (!this.isDirectory || !file.isDirectory) {
            throw IllegalStateException(
                "[FileUtil] Tried to copy a folder into a file or vice versa"
            )
        }

        var count = 0L
        val totalFiles = this.listFiles().size.toLong()
        this.listFiles().forEach {
            if (progressCallback.invoke(totalFiles, count)) {
                return
            }

            val rawName = it.name ?: return@forEach
            if (rawName.isBlank() || rawName == "." || rawName == ".." ||
                rawName.contains('/') || rawName.contains('\\') || rawName.contains('\u0000')
            ) {
                Log.warning("[FileUtil] Skipped unsafe entry name in copyFilesTo: $rawName")
                return@forEach
            }
            val baseCanon = file.canonicalFile
            val newFile = File(baseCanon, rawName).canonicalFile
            val basePrefix = baseCanon.path.trimEnd(File.separatorChar) + File.separatorChar
            if (!newFile.path.startsWith(basePrefix)) {
                Log.warning("[FileUtil] Blocked path traversal in copyFilesTo: $rawName")
                return@forEach
            }
            if (it.isDirectory) {
                newFile.mkdirs()
                DocumentFile.fromTreeUri(YuzuApplication.appContext, it.uri)?.copyFilesTo(newFile)
            } else {
                val inputStream =
                    YuzuApplication.appContext.contentResolver.openInputStream(it.uri)
                BufferedInputStream(inputStream).use { bos ->
                    if (!newFile.exists()) {
                        newFile.createNewFile()
                    }
                    newFile.outputStream().use { os -> bos.copyTo(os) }
                }
            }
            count++
        }
    }

    fun isRootTreeUri(uri: Uri): Boolean {
        val paths = uri.pathSegments
        return paths.size == 2 && PATH_TREE == paths[0]
    }

    fun closeQuietly(closeable: AutoCloseable?) {
        if (closeable != null) {
            try {
                closeable.close()
            } catch (rethrown: RuntimeException) {
                throw rethrown
            } catch (ignored: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[FileUtil] ${ignored.message ?: "error"}")
            }
        }
    }

    fun getExtension(uri: Uri): String {
        val fileName = getFilename(uri)
        return fileName.substring(fileName.lastIndexOf(".") + 1)
            .lowercase()
    }

    fun isTreeUriValid(uri: Uri): Boolean {
        if (uri.scheme == "file" || !uri.toString().startsWith("content://")) {
            val rawPath = if (uri.scheme == "file") uri.path ?: "" else uri.toString()
            var f = File(rawPath)
            if (!f.exists()) {
                val decoded = try { Uri.decode(rawPath) } catch (_: Exception) { rawPath }
                f = File(decoded)
            }
            return f.exists() && f.canRead()
        }
        if (canUseDirectFileAccess()) {
            val realPath = PathUtil.getPathFromUri(uri)
            if (realPath != null) {
                val f = File(realPath)
                if (f.exists() && f.canRead()) {
                    return true
                }
            }
        }
        if (!isSafUriReadable(uri)) {
            Log.warning("[FileUtil]: Skipping stale or unpermitted SAF URI: $uri")
            return false
        }

        val resolver = context.contentResolver
        val columns = arrayOf(
            DocumentsContract.Document.COLUMN_DOCUMENT_ID,
            DocumentsContract.Document.COLUMN_DISPLAY_NAME,
            DocumentsContract.Document.COLUMN_MIME_TYPE
        )
        return try {
            val treeDocId = try { DocumentsContract.getTreeDocumentId(uri) } catch (_: Exception) { "" }
            val treeUri = if (treeDocId.isNotEmpty()) DocumentsContract.buildTreeDocumentUri(uri.authority, treeDocId) else uri
            val docId: String = if (isRootTreeUri(uri)) {
                treeDocId.ifEmpty { DocumentsContract.getDocumentId(uri) }
            } else {
                DocumentsContract.getDocumentId(uri)
            }
            val childrenUri = DocumentsContract.buildChildDocumentsUriUsingTree(treeUri, docId)
            val cursor = resolver.query(childrenUri, columns, null, null, null)
            val hasCursor = cursor?.use { true } ?: false
            if (hasCursor) {
                true
            } else if (DocumentsContract.isTreeUri(uri)) {
                DocumentFile.fromTreeUri(context, uri)?.canRead() == true
            } else {
                false
            }
        } catch (_: Exception) {
            try {
                if (DocumentsContract.isTreeUri(uri)) {
                    DocumentFile.fromTreeUri(context, uri)?.canRead() == true
                } else {
                    false
                }
            } catch (_: Exception) {
                false
            }
        }
    }

    fun getInputStream(path: String) = if (path.contains("content://")) {
        Uri.parse(path).inputStream()
    } else {
        File(path).inputStream()
    }

    fun getOutputStream(path: String) = if (path.contains("content://")) {
        Uri.parse(path).outputStream()
    } else {
        File(path).outputStream()
    }

    @Throws(IOException::class)
    fun getStringFromFile(file: File): String =
        String(file.readBytes(), StandardCharsets.UTF_8)

    @Throws(IOException::class)
    fun getStringFromInputStream(stream: InputStream): String =
        String(stream.readBytes(), StandardCharsets.UTF_8)

    fun DocumentFile.inputStream(): InputStream =
        YuzuApplication.appContext.contentResolver.openInputStream(uri)!!

    fun DocumentFile.outputStream(): OutputStream =
        YuzuApplication.appContext.contentResolver.openOutputStream(uri)!!

    fun Uri.inputStream(): InputStream =
        YuzuApplication.appContext.contentResolver.openInputStream(this)!!

    fun Uri.outputStream(): OutputStream =
        YuzuApplication.appContext.contentResolver.openOutputStream(this)!!

    fun Uri.asDocumentFile(): DocumentFile? =
        DocumentFile.fromSingleUri(YuzuApplication.appContext, this)
}
