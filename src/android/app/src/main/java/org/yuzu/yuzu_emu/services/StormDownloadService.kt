// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.services

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.app.Service
import android.content.Context
import android.content.Intent
import android.content.pm.ServiceInfo
import android.os.Build
import android.os.IBinder
import androidx.core.app.NotificationCompat
import androidx.core.app.NotificationManagerCompat
import androidx.core.app.ServiceCompat
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.flow.collectLatest
import kotlinx.coroutines.launch
import org.yuzu.yuzu_emu.R
import org.yuzu.yuzu_emu.ui.main.MainActivity
import org.yuzu.yuzu_emu.utils.Log
import java.util.Locale

class StormDownloadService : Service() {

    private val serviceScope = CoroutineScope(Dispatchers.Main + Job())
    private var collectorJob: Job? = null
    private var lastNotificationUpdateTime = 0L
    @Volatile
    private var isInForeground = false

    private fun startForegroundCompat(notification: Notification) {
        val fgsType = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.UPSIDE_DOWN_CAKE) {
            ServiceInfo.FOREGROUND_SERVICE_TYPE_SPECIAL_USE
        } else {
            0
        }
        try {
            ServiceCompat.startForeground(this, DOWNLOAD_NOTIFICATION_ID, notification, fgsType)
            isInForeground = true
        } catch (err: Exception) {
            Log.warning("[StormDownloadService] startForegroundCompat failed: ${err.message ?: "error"}")
        }
    }

    private fun stopForegroundCompat() {
        isInForeground = false
        try {
            ServiceCompat.stopForeground(this, ServiceCompat.STOP_FOREGROUND_REMOVE)
        } catch (err: Exception) {
            Log.warning("[StormDownloadService] stopForegroundCompat failed: ${err.message ?: "error"}")
        }
    }

    private fun ensureForegroundPlaceholder(title: String? = null) {
        if (isInForeground) return
        val effectiveTitle = title?.takeIf { it.isNotBlank() }
            ?: StormDownloadManager.state.value?.game?.let { it.finalTitle.ifEmpty { it.title } }
            ?: getString(R.string.storm_dl_game_fallback)
        val builder = NotificationCompat.Builder(this, CHANNEL_ID)
            .setSmallIcon(R.drawable.ic_install)
            .setContentTitle("STORM GAMES WORLD: $effectiveTitle")
            .setContentText(getString(R.string.storm_dl_connecting))
            .setProgress(100, 0, true)
            .setOngoing(true)
            .setOnlyAlertOnce(true)
            .setVibrate(null)
            .setSound(null)
        startForegroundCompat(builder.build())
    }

    companion object {
        const val DOWNLOAD_NOTIFICATION_ID = 0x544F // "ST"
        const val CHANNEL_ID = "storm_downloads_channel"

        const val ACTION_START = "org.yuzu.yuzu_emu.services.ACTION_START"
        const val ACTION_PAUSE = "org.yuzu.yuzu_emu.services.ACTION_PAUSE"
        const val ACTION_RESUME = "org.yuzu.yuzu_emu.services.ACTION_RESUME"
        const val ACTION_CANCEL = "org.yuzu.yuzu_emu.services.ACTION_CANCEL"
        const val ACTION_STOP = "org.yuzu.yuzu_emu.services.ACTION_STOP"
        const val ACTION_UPDATE = "org.yuzu.yuzu_emu.services.ACTION_UPDATE"
        const val ACTION_COMPLETE = "org.yuzu.yuzu_emu.services.ACTION_COMPLETE"

        const val EXTRA_GAME_TITLE = "extra_game_title"
        const val EXTRA_IS_PAUSED = "extra_is_paused"
    }

    override fun onBind(intent: Intent?): IBinder? = null

    override fun onCreate() {
        super.onCreate()
        ensureNotificationChannel()
        startObservingProgress()
    }

    private fun ensureNotificationChannel() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
            val notificationManager = getSystemService(Context.NOTIFICATION_SERVICE) as? NotificationManager
            val channel = NotificationChannel(
                CHANNEL_ID,
                getString(R.string.storm_notif_channel_name),
                NotificationManager.IMPORTANCE_LOW
            ).apply {
                description = getString(R.string.storm_notif_channel_desc)
                setSound(null, null)
                enableVibration(false)
            }
            notificationManager?.createNotificationChannel(channel)
        }
    }

    private fun startObservingProgress() {
        collectorJob?.cancel()
        collectorJob = serviceScope.launch {
            StormDownloadManager.state.collectLatest { progress ->
                if (progress == null) return@collectLatest
                val now = System.currentTimeMillis()
                // Throttle notification updates to once per 800ms unless status changed
                if (now - lastNotificationUpdateTime >= 800 ||
                    progress.status == StormDownloadStatus.COMPLETED ||
                    progress.status == StormDownloadStatus.ERROR ||
                    progress.status == StormDownloadStatus.PAUSED) {
                    lastNotificationUpdateTime = now
                    updateNotification(progress)
                }
            }
        }
    }

    private fun updateNotification(progress: StormDownloadProgress) {
        val title = progress.game.finalTitle.ifEmpty { progress.game.title }
        val openIntent = PendingIntent.getActivity(
            this,
            0,
            Intent(this, MainActivity::class.java).apply {
                flags = Intent.FLAG_ACTIVITY_SINGLE_TOP or Intent.FLAG_ACTIVITY_CLEAR_TOP
            },
            PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT
        )

        val pauseResumeIntent = Intent(this, StormDownloadService::class.java).apply {
            action = if (progress.status == StormDownloadStatus.PAUSED) ACTION_RESUME else ACTION_PAUSE
        }
        val pauseResumePending = PendingIntent.getService(
            this,
            1,
            pauseResumeIntent,
            PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT
        )

        val cancelIntent = Intent(this, StormDownloadService::class.java).apply {
            action = ACTION_CANCEL
        }
        val cancelPending = PendingIntent.getService(
            this,
            2,
            cancelIntent,
            PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT
        )

        val builder = NotificationCompat.Builder(this, CHANNEL_ID)
            .setSmallIcon(R.drawable.ic_install)
            .setContentTitle("STORM GAMES WORLD: $title")
            .setContentIntent(openIntent)
            .setOnlyAlertOnce(true)
            .setVibrate(null)
            .setSound(null)

        when (progress.status) {
            StormDownloadStatus.CONNECTING -> {
                builder.setContentText(getString(R.string.storm_dl_connecting))
                    .setProgress(100, 0, true)
                    .setOngoing(true)
                    .addAction(R.drawable.ic_clear, getString(android.R.string.cancel), cancelPending)
                startForegroundCompat(builder.build())
            }

            StormDownloadStatus.DOWNLOADING -> {
                val subText = if (progress.speedMbps > 0.05) {
                    getString(R.string.storm_dl_subtext_speed_eta_fmt, String.format(Locale.ROOT, "%.1f", progress.speedMbps), progress.etaSeconds / 60)
                } else {
                    "${progress.progressPercent}%"
                }
                builder.setContentText(progress.statsText.ifEmpty { getString(R.string.storm_dl_progress_pct_fmt, progress.progressPercent) })
                    .setSubText(subText)
                    .setProgress(100, progress.progressPercent, false)
                    .setOngoing(true)
                    .addAction(R.drawable.ic_pause, getString(R.string.storm_world_btn_pause), pauseResumePending)
                    .addAction(R.drawable.ic_clear, getString(android.R.string.cancel), cancelPending)
                startForegroundCompat(builder.build())
            }

            StormDownloadStatus.PAUSED -> {
                builder.setContentText(getString(R.string.storm_dl_paused_pct_fmt, progress.progressPercent))
                    .setProgress(100, progress.progressPercent, false)
                    .setOngoing(true)
                    .addAction(R.drawable.ic_play, getString(R.string.storm_world_btn_resume), pauseResumePending)
                    .addAction(R.drawable.ic_clear, getString(android.R.string.cancel), cancelPending)
                startForegroundCompat(builder.build())
            }

            StormDownloadStatus.COMPLETED -> {
                builder.setContentText(getString(R.string.storm_dl_completed))
                    .setProgress(0, 0, false)
                    .setOngoing(false)
                    .setAutoCancel(true)
                try {
                    NotificationManagerCompat.from(this).notify(DOWNLOAD_NOTIFICATION_ID + 1, builder.build())
                    stopForegroundCompat()
                } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[StormDownloadService] ${err.message ?: "error"}") }
                stopSelf()
            }

            StormDownloadStatus.ERROR -> {
                builder.setContentText(progress.errorMessage.ifEmpty { getString(R.string.storm_dl_error_default) })
                    .setProgress(0, 0, false)
                    .setOngoing(false)
                    .setAutoCancel(true)
                try {
                    NotificationManagerCompat.from(this).notify(DOWNLOAD_NOTIFICATION_ID + 2, builder.build())
                    stopForegroundCompat()
                } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[StormDownloadService] ${err.message ?: "error"}") }
                stopSelf()
            }

            StormDownloadStatus.CANCELLED, StormDownloadStatus.IDLE -> {
                try {
                    stopForegroundCompat()
                    NotificationManagerCompat.from(this).cancel(DOWNLOAD_NOTIFICATION_ID)
                } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[StormDownloadService] ${err.message ?: "error"}") }
                stopSelf()
            }
        }
    }

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        val action = intent?.action
        when (action) {
            ACTION_START -> {
                val gameTitle = intent.getStringExtra(EXTRA_GAME_TITLE) ?: getString(R.string.storm_dl_game_fallback)
                val builder = NotificationCompat.Builder(this, CHANNEL_ID)
                    .setSmallIcon(R.drawable.ic_install)
                    .setContentTitle("STORM GAMES WORLD: $gameTitle")
                    .setContentText(getString(R.string.storm_dl_connecting))
                    .setProgress(100, 0, true)
                    .setOngoing(true)
                startForegroundCompat(builder.build())
            }

            ACTION_PAUSE -> {
                ensureForegroundPlaceholder(intent.getStringExtra(EXTRA_GAME_TITLE))
                StormDownloadManager.pauseDownload(this)
            }

            ACTION_RESUME -> {
                ensureForegroundPlaceholder(intent.getStringExtra(EXTRA_GAME_TITLE))
                StormDownloadManager.resumeDownload(this)
            }

            ACTION_UPDATE -> {
                val current = StormDownloadManager.state.value
                if (current != null) {
                    updateNotification(current)
                } else {
                    ensureForegroundPlaceholder(intent.getStringExtra(EXTRA_GAME_TITLE))
                }
            }

            ACTION_CANCEL, ACTION_STOP -> {
                StormDownloadManager.cancelDownload(this)
                try {
                    stopForegroundCompat()
                    NotificationManagerCompat.from(this).cancel(DOWNLOAD_NOTIFICATION_ID)
                } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[StormDownloadService] ${err.message ?: "error"}") }
                stopSelfResult(startId)
                return START_NOT_STICKY
            }

            ACTION_COMPLETE -> {
                try {
                    stopForegroundCompat()
                } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[StormDownloadService] ${err.message ?: "error"}") }
                stopSelfResult(startId)
                return START_NOT_STICKY
            }

            else -> {
                ensureForegroundPlaceholder()
            }
        }
        return START_STICKY
    }

    override fun onDestroy() {
        collectorJob?.cancel()
        try {
            NotificationManagerCompat.from(this).cancel(DOWNLOAD_NOTIFICATION_ID)
        } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[StormDownloadService] ${err.message ?: "error"}") }
        super.onDestroy()
    }
}
