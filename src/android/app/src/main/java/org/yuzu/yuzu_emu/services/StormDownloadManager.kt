// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.services
import org.yuzu.yuzu_emu.YuzuApplication
import org.yuzu.yuzu_emu.R

import android.content.Context
import android.content.Intent
import android.net.Uri
import android.os.Build
import android.os.Environment
import androidx.core.content.ContextCompat
import androidx.documentfile.provider.DocumentFile
import androidx.preference.PreferenceManager
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.CoroutineExceptionHandler
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.launch
import okhttp3.Call
import okhttp3.ConnectionPool
import okhttp3.Dispatcher
import okhttp3.OkHttpClient
import okhttp3.Protocol
import okhttp3.Request
import org.yuzu.yuzu_emu.fragments.StormWorldGameItem
import org.yuzu.yuzu_emu.utils.FileUtil
import org.yuzu.yuzu_emu.utils.Log
import org.yuzu.yuzu_emu.utils.NativeConfig
import java.io.BufferedInputStream
import java.io.BufferedOutputStream
import java.io.File
import java.io.FileOutputStream
import java.io.InputStream
import java.io.OutputStream
import java.security.MessageDigest
import java.text.DecimalFormat
import java.text.DecimalFormatSymbols
import java.util.Locale
import java.util.concurrent.TimeUnit

enum class StormDownloadStatus {
    IDLE,
    CONNECTING,
    DOWNLOADING,
    PAUSED,
    COMPLETED,
    ERROR,
    CANCELLED
}

data class StormDownloadProgress(
    val game: StormWorldGameItem,
    val status: StormDownloadStatus,
    val progressPercent: Int = 0,
    val downloadedBytes: Long = 0L,
    val totalBytes: Long = 0L,
    val speedMbps: Double = 0.0,
    val etaSeconds: Int = 0,
    val statsText: String = "",
    val errorMessage: String = ""
)

object StormDownloadManager {

    private val exceptionHandler = CoroutineExceptionHandler { _, throwable ->
        Log.error("[StormDownloadManager] Uncaught download error: ${throwable.message}")
        val curr = _state.value
        if (curr != null) {
            _state.value = curr.copy(
                status = StormDownloadStatus.ERROR,
                errorMessage = throwable.message ?: YuzuApplication.getLocalizedContext().getString(R.string.storm_dl_error_default),
                statsText = YuzuApplication.getLocalizedContext().getString(R.string.storm_dl_stats_error_fmt, throwable.message ?: YuzuApplication.getLocalizedContext().getString(R.string.storm_world_error_network_default))
            )
        }
    }
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.IO + exceptionHandler)
    private var downloadJob: Job? = null
    private var activeCall: Call? = null

    private val _state = MutableStateFlow<StormDownloadProgress?>(null)
    val state: StateFlow<StormDownloadProgress?> = _state.asStateFlow()

    private val queueLock = Any()
    private val downloadQueue = ArrayDeque<StormWorldGameItem>()
    private val _queueVersion = MutableStateFlow(0)
    val queueVersion: StateFlow<Int> = _queueVersion.asStateFlow()

    @Volatile
    var isPaused: Boolean = false
        private set

    @Volatile
    var isCancelled: Boolean = false
        private set

    val httpClient: OkHttpClient by lazy {
        val dispatcher = Dispatcher().apply {
            maxRequests = 64
            maxRequestsPerHost = 16
        }
        val pool = ConnectionPool(32, 5, TimeUnit.MINUTES)
        OkHttpClient.Builder()
            .dispatcher(dispatcher)
            .connectionPool(pool)
            .protocols(listOf(Protocol.HTTP_1_1))
            .connectTimeout(30, TimeUnit.SECONDS)
            .readTimeout(60, TimeUnit.SECONDS)
            .writeTimeout(60, TimeUnit.SECONDS)
            .retryOnConnectionFailure(true)
            .build()
    }

    private val decimalFormat = DecimalFormat("#,##0.0", DecimalFormatSymbols(Locale("ru", "RU")).apply {
        groupingSeparator = ' '
        decimalSeparator = ','
    })

    fun isDownloading(): Boolean {
        val current = _state.value ?: return false
        return current.status == StormDownloadStatus.CONNECTING ||
               current.status == StormDownloadStatus.DOWNLOADING
    }

    fun getCurrentGame(): StormWorldGameItem? = _state.value?.game

    fun isQueued(game: StormWorldGameItem): Boolean {
        synchronized(queueLock) {
            return downloadQueue.any { it.id == game.id && it.extensionClean == game.extensionClean }
        }
    }

    fun queuePosition(game: StormWorldGameItem): Int {
        synchronized(queueLock) {
            val idx = downloadQueue.indexOfFirst { it.id == game.id && it.extensionClean == game.extensionClean }
            return if (idx >= 0) idx + 1 else 0
        }
    }

    fun getQueueSize(): Int {
        synchronized(queueLock) {
            return downloadQueue.size
        }
    }

    fun toggleQueue(context: Context, game: StormWorldGameItem) {
        if (!isDownloading()) {
            startDownload(context, game)
            return
        }
        val cur = getCurrentGame()
        if (cur != null && cur.id == game.id && cur.extensionClean == game.extensionClean) {
            return
        }
        synchronized(queueLock) {
            val idx = downloadQueue.indexOfFirst { it.id == game.id && it.extensionClean == game.extensionClean }
            if (idx >= 0) {
                downloadQueue.removeAt(idx)
            } else {
                downloadQueue.addLast(game)
            }
        }
        _queueVersion.value = _queueVersion.value + 1
    }

    fun startDownload(context: Context, game: StormWorldGameItem) {
        if (isDownloading()) {
            val cur = getCurrentGame()
            if (cur == null || cur.id != game.id || cur.extensionClean != game.extensionClean) {
                toggleQueue(context, game)
            }
            return
        }

        isCancelled = false
        isPaused = false

        val initialProgress = StormDownloadProgress(
            game = game,
            status = StormDownloadStatus.CONNECTING,
            statsText = YuzuApplication.getLocalizedContext().getString(R.string.storm_dl_connecting)
        )
        _state.value = initialProgress

        // Start Foreground Service so Android won't kill download in background
        val serviceIntent = Intent(context, StormDownloadService::class.java).apply {
            action = StormDownloadService.ACTION_START
            putExtra(StormDownloadService.EXTRA_GAME_TITLE, game.finalTitle.ifEmpty { game.title })
        }
        try {
            ContextCompat.startForegroundService(context, serviceIntent)
        } catch (e: Exception) {
            Log.error("[StormDownloadManager] Failed to start foreground service: ${e.message}")
        }

        downloadJob?.cancel()
        downloadJob = scope.launch {
            try {
                runDownloadLoop(context.applicationContext, game)
            } catch (t: Exception) {
                if (t is CancellationException) throw t
                Log.error("[StormDownloadManager] Download failed with exception: ${t.message}")
                val curr = _state.value
                if (curr != null) {
                    _state.value = curr.copy(
                        status = StormDownloadStatus.ERROR,
                        errorMessage = t.message ?: YuzuApplication.getLocalizedContext().getString(R.string.storm_dl_error_default),
                        statsText = YuzuApplication.getLocalizedContext().getString(R.string.storm_dl_stats_error_fmt, t.message ?: YuzuApplication.getLocalizedContext().getString(R.string.storm_world_error_network_default))
                    )
                }
            }
        }
    }

    fun pauseDownload(context: Context) {
        if (!isDownloading()) return
        isPaused = true
        activeCall?.cancel()
        activeCall = null

        val curr = _state.value
        if (curr != null) {
            _state.value = curr.copy(
                status = StormDownloadStatus.PAUSED,
                statsText = YuzuApplication.getLocalizedContext().getString(R.string.storm_dl_paused)
            )
        }

        val serviceIntent = Intent(context, StormDownloadService::class.java).apply {
            action = StormDownloadService.ACTION_UPDATE
            putExtra(StormDownloadService.EXTRA_IS_PAUSED, true)
        }
        try {
            context.startService(serviceIntent)
        } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[StormDownloadManager] ${err.message ?: "error"}") }
    }

    fun resumeDownload(context: Context) {
        val curr = _state.value ?: return
        if (curr.status != StormDownloadStatus.PAUSED) return
        startDownload(context, curr.game)
    }

    fun togglePause(context: Context) {
        if (isPaused) {
            resumeDownload(context)
        } else {
            pauseDownload(context)
        }
    }

    fun cancelDownload(context: Context? = null) {
        synchronized(queueLock) {
            downloadQueue.clear()
        }
        _queueVersion.value = _queueVersion.value + 1
        isCancelled = true
        isPaused = false
        activeCall?.cancel()
        activeCall = null
        downloadJob?.cancel()

        val curr = _state.value
        if (curr != null) {
            _state.value = curr.copy(
                status = StormDownloadStatus.CANCELLED,
                statsText = YuzuApplication.getLocalizedContext().getString(R.string.storm_dl_cancelled)
            )
        }

        context?.let { ctx ->
            val serviceIntent = Intent(ctx, StormDownloadService::class.java).apply {
                action = StormDownloadService.ACTION_STOP
            }
            try {
                ctx.startService(serviceIntent)
            } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[StormDownloadManager] ${err.message ?: "error"}") }
        }
    }

    const val PREF_CUSTOM_DOWNLOAD_DIR = "storm_world_custom_download_dir"

    sealed class TargetStorage {
        data class Saf(val docTree: DocumentFile, val uri: Uri) : TargetStorage()
        data class RegularFile(val folder: File) : TargetStorage()
    }

    data class StreamTarget(
        var outputStream: OutputStream,
        var existingBytes: Long,
        val safTree: DocumentFile?,
        val safDocFile: DocumentFile?,
        val normalFile: File?,
        val isSaf: Boolean,
        val targetDescription: String
    )

    private fun tryOpenStream(
        appContext: Context,
        target: TargetStorage,
        partFilename: String
    ): StreamTarget? {
        return try {
            when (target) {
                is TargetStorage.Saf -> {
                    val safTree = target.docTree
                    if (!safTree.exists() || !safTree.canWrite()) {
                        Log.warning("[StormDownloadManager] SAF directory not writable or missing: ${target.uri}")
                        return null
                    }
                    var targetDocPart = safTree.findFile(partFilename)
                    var existingBytes = 0L
                    var outputStream: OutputStream? = null

                    if (targetDocPart != null && targetDocPart.exists()) {
                        existingBytes = targetDocPart.length()
                        outputStream = appContext.contentResolver.openOutputStream(targetDocPart.uri, "wa")
                    }
                    if (outputStream == null) {
                        if (targetDocPart == null || !targetDocPart.exists()) {
                            targetDocPart = safTree.createFile("application/octet-stream", partFilename)
                        }
                        if (targetDocPart != null && targetDocPart.exists()) {
                            outputStream = appContext.contentResolver.openOutputStream(targetDocPart.uri, "w")
                            existingBytes = 0L
                        }
                    }

                    if (outputStream != null && targetDocPart != null) {
                        StreamTarget(
                            outputStream = outputStream,
                            existingBytes = existingBytes,
                            safTree = safTree,
                            safDocFile = targetDocPart,
                            normalFile = null,
                            isSaf = true,
                            targetDescription = safTree.name ?: "SAF"
                        )
                    } else {
                        Log.warning("[StormDownloadManager] Could not open SAF stream in ${safTree.name}")
                        null
                    }
                }
                is TargetStorage.RegularFile -> {
                    val folder = target.folder
                    if (!folder.exists()) {
                        folder.mkdirs()
                    }
                    if (!folder.exists() || !folder.canWrite()) {
                        Log.warning("[StormDownloadManager] Directory not writable: ${folder.absolutePath}")
                        return null
                    }
                    val normalFile = File(folder, partFilename)
                    val existingBytes = if (normalFile.exists()) normalFile.length() else 0L
                    val outputStream = FileOutputStream(normalFile, true)
                    StreamTarget(
                        outputStream = outputStream,
                        existingBytes = existingBytes,
                        safTree = null,
                        safDocFile = null,
                        normalFile = normalFile,
                        isSaf = false,
                        targetDescription = folder.name
                    )
                }
            }
        } catch (e: Exception) {
            Log.error("[StormDownloadManager] tryOpenStream failed: ${e.message}")
            null
        }
    }

    fun getCandidateTargets(context: Context): List<TargetStorage> {
        val candidates = mutableListOf<TargetStorage>()
        val prefs = PreferenceManager.getDefaultSharedPreferences(context)

        // 1. User-selected custom download directory
        val customUriStr = prefs.getString(PREF_CUSTOM_DOWNLOAD_DIR, null)
        if (!customUriStr.isNullOrBlank()) {
            try {
                val uri = Uri.parse(customUriStr)
                if (uri.scheme == "content") {
                    val tree = DocumentFile.fromTreeUri(context, uri)
                    if (tree != null && tree.exists() && tree.canWrite()) {
                        candidates.add(TargetStorage.Saf(tree, uri))
                    }
                } else {
                    val path = uri.path ?: customUriStr
                    val f = File(path)
                    candidates.add(TargetStorage.RegularFile(f))
                }
            } catch (e: Exception) {
                Log.error("[StormDownloadManager] Error resolving custom download dir: ${e.message}")
            }
        }

        // 2. Configured game directories (prefer actual games directories over mod/cheat/patch paths)
        val gameDirs = NativeConfig.getGameDirs().filter { it.uriString.isNotBlank() }
        val sortedDirs = gameDirs.sortedBy { dir ->
            val s = dir.uriString.lowercase(Locale.ROOT)
            if (s.contains("mod") || s.contains("cheat") || s.contains("60fps") || s.contains("patch")) 1 else 0
        }

        for (dir in sortedDirs) {
            try {
                val uri = Uri.parse(dir.uriString)
                if (uri.scheme == "content") {
                    val tree = DocumentFile.fromTreeUri(context, uri)
                    if (tree != null && tree.exists() && tree.canWrite()) {
                        candidates.add(TargetStorage.Saf(tree, uri))
                    }
                } else {
                    val path = uri.path ?: dir.uriString
                    val f = File(path)
                    candidates.add(TargetStorage.RegularFile(f))
                }
            } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[StormDownloadManager] ${err.message ?: "error"}") }
        }

        // 3. Standard public Downloads/STORM_SWITCH_GAMES
        try {
            val pubDir = File(
                Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_DOWNLOADS),
                "STORM_SWITCH_GAMES"
            )
            candidates.add(TargetStorage.RegularFile(pubDir))
        } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[StormDownloadManager] ${err.message ?: "error"}") }

        // 4. Guaranteed app-specific external storage (always 100% accessible on all Android versions)
        val appFiles = context.getExternalFilesDir("games") ?: File(context.filesDir, "games")
        candidates.add(TargetStorage.RegularFile(appFiles))

        return candidates
    }

    private suspend fun runDownloadLoop(appContext: Context, game: StormWorldGameItem) {
        val rawBase = (if (game.finalTitle.isNotEmpty()) game.finalTitle else game.title)
            .replace(Regex("[\\\\/:*?\"<>|]"), "_")
            .trim()
        val cleanTitle = rawBase
            .removeSuffix(".nsp").removeSuffix(".NSP")
            .removeSuffix(".nsz").removeSuffix(".NSZ")
            .removeSuffix(".xci").removeSuffix(".XCI")
            .removeSuffix(".xcz").removeSuffix(".XCZ")
            .trim()
        val baseFilename = "$cleanTitle${game.realExtension}"
        val partFilename = "$baseFilename.part"

        var activeTarget: StreamTarget? = null
        for (candidate in getCandidateTargets(appContext)) {
            val st = tryOpenStream(appContext, candidate, partFilename)
            if (st != null) {
                activeTarget = st
                break
            }
        }

        if (activeTarget == null) {
            throw RuntimeException(appContext.getString(R.string.storm_dl_err_open_dir))
        }

        var retryCount = 0
        val maxRetries = 10
        var completed = false
        var expectedFileSha256 = ""

        while (retryCount <= maxRetries && !isCancelled && !isPaused && !completed) {
            var inputStream: InputStream? = null
            var bufferedOut: BufferedOutputStream? = null

            try {
                val currentTarget = activeTarget ?: run {
                    for (candidate in getCandidateTargets(appContext)) {
                        val st = tryOpenStream(appContext, candidate, partFilename)
                        if (st != null) {
                            activeTarget = st
                            break
                        }
                    }
                    activeTarget ?: throw RuntimeException(appContext.getString(R.string.storm_dl_err_open_file))
                }

                var existingBytes = currentTarget.existingBytes

                val fmtQuery = if (game.extensionVerified && game.extensionClean.isNotEmpty()) "?format=${game.extensionClean.lowercase(Locale.ROOT)}" else ""
                val downloadUrl = "https://stormgamesworld.ru/api/games/${game.rawGameId}/download$fmtQuery"
                if (!downloadUrl.startsWith("https://", ignoreCase = true)) {
                    throw SecurityException("Non-HTTPS download blocked: $downloadUrl")
                }
                val reqBuilder = Request.Builder()
                    .url(downloadUrl)
                    .header("User-Agent", org.yuzu.yuzu_emu.utils.StormNetwork.USER_AGENT)

                if (existingBytes > 0L) {
                    reqBuilder.header("Range", "bytes=$existingBytes-")
                }

                val req = reqBuilder.build()
                val call = httpClient.newCall(req)
                activeCall = call

                val resumeMsg = if (existingBytes > 0L) {
                    val mb = existingBytes / (1024 * 1024)
                    appContext.getString(R.string.storm_dl_resuming_fmt, mb, currentTarget.targetDescription)
                } else {
                    appContext.getString(R.string.storm_dl_connecting_target_fmt, currentTarget.targetDescription)
                }
                _state.value = _state.value?.copy(
                    status = StormDownloadStatus.DOWNLOADING,
                    downloadedBytes = existingBytes,
                    statsText = resumeMsg
                )

                val resp = call.execute()

                if (resp.code == 416) {
                    try { currentTarget.outputStream.close() } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[StormDownloadManager] ${err.message ?: "error"}") }
                    completed = true
                    break
                }

                if (!resp.isSuccessful) {
                    throw RuntimeException("HTTP ${resp.code}: ${resp.message}")
                }

                val headerSha256 = listOf("X-Checksum-SHA256", "X-Content-SHA256", "X-SHA256", "X-File-SHA256")
                    .firstNotNullOfOrNull { h ->
                        org.yuzu.yuzu_emu.updater.APKDownloader.normalizeSha256(resp.header(h))
                            .takeIf { it.isNotEmpty() }
                    } ?: ""
                if (headerSha256.isNotEmpty()) {
                    expectedFileSha256 = headerSha256
                }

                val body = resp.body ?: throw RuntimeException(appContext.getString(R.string.storm_dl_err_empty_body))
                val isPartial = (resp.code == 206)

                if (existingBytes > 0L && !isPartial) {
                    try { currentTarget.outputStream.close() } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[StormDownloadManager] ${err.message ?: "error"}") }
                    val reopened = if (currentTarget.isSaf && currentTarget.safDocFile != null) {
                        appContext.contentResolver.openOutputStream(currentTarget.safDocFile.uri, "w")
                    } else if (currentTarget.normalFile != null) {
                        FileOutputStream(currentTarget.normalFile, false)
                    } else null

                    if (reopened != null) {
                        currentTarget.outputStream = reopened
                    }
                    existingBytes = 0L
                    currentTarget.existingBytes = 0L
                }

                val streamLen = body.contentLength()
                val totalBytes = if (isPartial) {
                    existingBytes + (if (streamLen > 0) streamLen else 0L)
                } else {
                    if (streamLen > 0) streamLen else game.fileSizeBytes
                }

                val bufferSize = 1024 * 1024 // 1 MB buffer for high throughput
                bufferedOut = BufferedOutputStream(currentTarget.outputStream, bufferSize)
                val bufferedIn = BufferedInputStream(body.byteStream(), bufferSize)
                inputStream = bufferedIn
                val buffer = ByteArray(bufferSize)

                var totalRead = existingBytes
                var lastUpdateTime = System.currentTimeMillis()
                var bytesSinceLastUpdate = 0L
                var currentSpeedMbps = 0.0

                while (true) {
                    if (isPaused || isCancelled) break
                    val bytesRead = bufferedIn.read(buffer)
                    if (bytesRead == -1) break

                    bufferedOut.write(buffer, 0, bytesRead)
                    totalRead += bytesRead
                    bytesSinceLastUpdate += bytesRead

                    val now = System.currentTimeMillis()
                    val delta = now - lastUpdateTime
                    if (delta >= 500) {
                        currentSpeedMbps = (bytesSinceLastUpdate.toDouble() / (1024.0 * 1024.0)) / (delta.toDouble() / 1000.0)
                        bytesSinceLastUpdate = 0L
                        lastUpdateTime = now

                        val pct = if (totalBytes > 0) ((totalRead * 100) / totalBytes).toInt() else 0
                        val recMb = totalRead.toDouble() / (1024.0 * 1024.0)
                        val totMb = if (totalBytes > 0) totalBytes.toDouble() / (1024.0 * 1024.0) else 0.0
                        val remMb = (totMb - recMb).coerceAtLeast(0.0)
                        val etaSec = if (currentSpeedMbps > 0.05) (remMb / currentSpeedMbps).toInt() else 0

                        val statsText = if (totMb > 0) {
                            val line1 = appContext.getString(R.string.storm_dl_stats_line1_total_fmt, decimalFormat.format(recMb), decimalFormat.format(totMb), pct)
                            val line2 = appContext.getString(R.string.storm_dl_stats_line2_eta_fmt, decimalFormat.format(currentSpeedMbps), etaSec / 60, etaSec % 60)
                            "$line1\n$line2"
                        } else {
                            val line1 = appContext.getString(R.string.storm_dl_stats_line1_nototal_fmt, decimalFormat.format(recMb))
                            val line2 = appContext.getString(R.string.storm_dl_stats_line2_speed_fmt, decimalFormat.format(currentSpeedMbps))
                            "$line1\n$line2"
                        }

                        _state.value = StormDownloadProgress(
                            game = game,
                            status = StormDownloadStatus.DOWNLOADING,
                            progressPercent = pct,
                            downloadedBytes = totalRead,
                            totalBytes = totalBytes,
                            speedMbps = currentSpeedMbps,
                            etaSeconds = etaSec,
                            statsText = statsText
                        )
                    }
                }

                bufferedOut.flush()

                if (!isPaused && !isCancelled) {
                    if (totalBytes > 0 && totalRead < totalBytes) {
                        throw java.io.IOException("Incomplete transfer: received $totalRead of $totalBytes bytes")
                    }
                    completed = true
                    break
                }

            } catch (e: Exception) {
                if (isPaused || isCancelled) break
                Log.error("[StormDownloadManager] Interrupted: ${e.message}")
                retryCount++

                try { bufferedOut?.flush() } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[StormDownloadManager] ${err.message ?: "error"}") }
                try { bufferedOut?.close() } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[StormDownloadManager] ${err.message ?: "error"}") }
                activeTarget = null

                if (retryCount <= maxRetries) {
                    _state.value = _state.value?.copy(
                        statsText = appContext.getString(R.string.storm_dl_reconnecting_fmt, e.localizedMessage ?: appContext.getString(R.string.storm_dl_err_connection_lost), retryCount, maxRetries)
                    )
                    delay(retryCount * 1200L)
                } else {
                    _state.value = _state.value?.copy(
                        status = StormDownloadStatus.ERROR,
                        errorMessage = e.message ?: appContext.getString(R.string.storm_dl_err_connection_lost),
                        statsText = appContext.getString(R.string.storm_dl_stats_error_long_fmt, e.localizedMessage ?: "")
                    )
                    break
                }
            } finally {
                try { inputStream?.close() } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[StormDownloadManager] ${err.message ?: "error"}") }
                try { bufferedOut?.flush() } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[StormDownloadManager] ${err.message ?: "error"}") }
                try { bufferedOut?.close() } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[StormDownloadManager] ${err.message ?: "error"}") }
            }
        }

        val target = activeTarget
        if (completed && target != null) {
            if (expectedFileSha256.isNotEmpty()) {
                val actualSha = try {
                    val digest = MessageDigest.getInstance("SHA-256")
                    val verifyStream = if (target.isSaf && target.safDocFile != null) {
                        appContext.contentResolver.openInputStream(target.safDocFile.uri)
                    } else if (target.normalFile != null) {
                        target.normalFile.inputStream()
                    } else null
                    if (verifyStream == null) {
                        ""
                    } else {
                        verifyStream.use { ins ->
                            val buf = ByteArray(1024 * 1024)
                            var n: Int
                            while (ins.read(buf).also { n = it } != -1) {
                                digest.update(buf, 0, n)
                            }
                        }
                        digest.digest().joinToString("") { "%02x".format(it) }
                    }
                } catch (e: Exception) {
                    Log.error("[StormDownloadManager] SHA-256 verification error: ${e.message}")
                    ""
                }
                if (actualSha.isEmpty() || !actualSha.equals(expectedFileSha256, ignoreCase = true)) {
                    Log.error("[StormDownloadManager] SHA-256 mismatch for $baseFilename: expected=$expectedFileSha256 actual=$actualSha")
                    try {
                        if (target.isSaf) target.safDocFile?.delete() else target.normalFile?.delete()
                    } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[StormDownloadManager] ${err.message ?: "error"}") }
                    _state.value = _state.value?.copy(
                        status = StormDownloadStatus.ERROR,
                        errorMessage = "SHA-256 integrity mismatch"
                    )
                    return
                }
            }
            try {
                val safDoc = target.safDocFile
                val normalF = target.normalFile
                if (target.isSaf && safDoc != null) {
                    val existingFinal = target.safTree?.findFile(baseFilename)
                    if (existingFinal != null && existingFinal.exists()) {
                        existingFinal.delete()
                    }
                    safDoc.renameTo(baseFilename)
                } else if (normalF != null) {
                    val finalFile = File(normalF.parentFile, baseFilename)
                    if (finalFile.exists()) finalFile.delete()
                    normalF.renameTo(finalFile)
                }
            } catch (e: Exception) {
                Log.error("[StormDownloadManager] Rename error: ${e.message}")
            }

            game.isDownloaded = true
            _state.value = StormDownloadProgress(
                game = game,
                status = StormDownloadStatus.COMPLETED,
                progressPercent = 100,
                statsText = appContext.getString(R.string.storm_dl_completed)
            )

            val serviceIntent = Intent(appContext, StormDownloadService::class.java).apply {
                action = StormDownloadService.ACTION_COMPLETE
                putExtra(StormDownloadService.EXTRA_GAME_TITLE, game.finalTitle.ifEmpty { game.title })
            }
            try {
                appContext.startService(serviceIntent)
            } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[StormDownloadManager] ${err.message ?: "error"}") }

            val nextQueued = synchronized(queueLock) {
                if (downloadQueue.isNotEmpty()) downloadQueue.removeFirst() else null
            }
            if (nextQueued != null) {
                _queueVersion.value = _queueVersion.value + 1
                scope.launch {
                    startDownload(appContext, nextQueued)
                }
            }

        } else if (isPaused) {
            val curr = _state.value
            if (curr != null) {
                _state.value = curr.copy(
                    status = StormDownloadStatus.PAUSED,
                    statsText = YuzuApplication.getLocalizedContext().getString(R.string.storm_dl_paused)
                )
            }
        } else if (!isCancelled && _state.value?.status != StormDownloadStatus.ERROR) {
            _state.value = _state.value?.copy(
                status = StormDownloadStatus.ERROR,
                statsText = appContext.getString(R.string.storm_dl_interrupted_resume)
            )
        }
    }
}
