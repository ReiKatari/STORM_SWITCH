// SPDX-FileCopyrightText: 2023 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

package org.yuzu.yuzu_emu.utils

import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.drawable.LayerDrawable
import android.widget.ImageView
import androidx.core.content.res.ResourcesCompat
import androidx.core.graphics.drawable.IconCompat
import androidx.core.graphics.drawable.toBitmap
import androidx.core.graphics.drawable.toDrawable
import androidx.lifecycle.LifecycleOwner
import coil.ImageLoader
import coil.decode.DataSource
import coil.fetch.DrawableResult
import coil.fetch.FetchResult
import coil.fetch.Fetcher
import coil.key.Keyer
import coil.memory.MemoryCache
import coil.request.ImageRequest
import coil.request.Options
import org.yuzu.yuzu_emu.R
import org.yuzu.yuzu_emu.YuzuApplication
import org.yuzu.yuzu_emu.model.Game

import java.io.File

class GameIconFetcher(
    private val game: Game,
    private val options: Options
) : Fetcher {
    override suspend fun fetch(): FetchResult {
        val decoded = try {
            getOrCacheGameIcon(game, options.context)
        } catch (err: Exception) { org.yuzu.yuzu_emu.utils.Log.warning("[GameIconUtils] ${err.message ?: "error"}")
            null
        }
        val drawable = decoded?.toDrawable(options.context.resources)
            ?: androidx.core.content.ContextCompat.getDrawable(options.context, R.drawable.default_icon)!!
        return DrawableResult(
            drawable = drawable,
            isSampled = false,
            dataSource = DataSource.DISK
        )
    }

    private fun getOrCacheGameIcon(game: Game, context: android.content.Context): Bitmap? {
        val cacheKey = if (game.programIdHex.isNotEmpty() && game.programIdHex != "0") {
            game.programIdHex
        } else {
            "game_${Integer.toHexString(game.path.hashCode())}"
        }
        val iconDir = File(context.cacheDir, "game_icons")
        if (!iconDir.exists()) {
            iconDir.mkdirs()
        }
        val iconFile = File(iconDir, "$cacheKey.png")
        if (iconFile.exists() && iconFile.length() > 0) {
            val opts = BitmapFactory.Options().apply {
                if (GameIconUtils.isLowRamDevice) {
                    inPreferredConfig = Bitmap.Config.RGB_565
                }
            }
            val cachedBmp = BitmapFactory.decodeFile(iconFile.absolutePath, opts)
            if (cachedBmp != null) {
                return cachedBmp
            }
        }

        val decoded = decodeGameIcon(game.path) ?: return null
        try {
            val tempFile = File(iconDir, "$cacheKey.tmp")
            tempFile.outputStream().use { out ->
                decoded.compress(Bitmap.CompressFormat.PNG, 100, out)
            }
            if (tempFile.exists()) {
                tempFile.renameTo(iconFile)
            }
        } catch (e: Exception) {
            Log.error("[GameIconFetcher] Failed to cache icon to disk: ${e.message}")
        }
        return decoded
    }

    private fun decodeGameIcon(uri: String): Bitmap? {
        val data = GameMetadata.getIcon(uri)
        if (data.isEmpty()) return null
        val opts = BitmapFactory.Options().apply {
            if (GameIconUtils.isLowRamDevice) {
                inPreferredConfig = Bitmap.Config.RGB_565
            }
        }
        return BitmapFactory.decodeByteArray(
            data,
            0,
            data.size,
            opts
        )
    }

    class Factory : Fetcher.Factory<Game> {
        override fun create(data: Game, options: Options, imageLoader: ImageLoader): Fetcher =
            GameIconFetcher(data, options)
    }
}

class GameIconKeyer : Keyer<Game> {
    override fun key(data: Game, options: Options): String = data.path
}

object GameIconUtils {
    internal val isLowRamDevice: Boolean by lazy {
        try {
            val am = YuzuApplication.appContext.getSystemService(android.content.Context.ACTIVITY_SERVICE) as android.app.ActivityManager
            val memInfo = android.app.ActivityManager.MemoryInfo()
            am.getMemoryInfo(memInfo)
            memInfo.totalMem <= (4608L * 1024L * 1024L)
        } catch (_: Exception) {
            true
        }
    }

    val imageLoader: ImageLoader by lazy {
        val ctx = YuzuApplication.appContext
        val memCachePercent = if (isLowRamDevice) 0.08 else 0.15
        ImageLoader.Builder(ctx)
            .components {
                add(GameIconKeyer())
                add(GameIconFetcher.Factory())
            }
            .memoryCache {
                MemoryCache.Builder(ctx)
                    .maxSizePercent(memCachePercent)
                    .build()
            }
            .allowRgb565(isLowRamDevice)
            .crossfade(true)
            .build()
    }

    fun clearMemoryCache() {
        runCatching { imageLoader.memoryCache?.clear() }
    }

    fun loadGameIcon(game: Game, imageView: ImageView) {
        val request = ImageRequest.Builder(YuzuApplication.appContext)
            .data(game)
            .target(imageView)
            .error(R.drawable.default_icon)
            .build()
        imageLoader.enqueue(request)
    }

    fun loadRemoteCoverChain(
        urls: List<String>,
        imageView: ImageView,
        index: Int = 0,
        expectedTag: Any? = null,
        onExhausted: (() -> Unit)? = null
    ) {
        if (expectedTag != null && imageView.tag != expectedTag) {
            return
        }
        if (index >= urls.size) {
            onExhausted?.invoke()
            return
        }
        val url = urls[index]
        val request = ImageRequest.Builder(YuzuApplication.appContext)
            .data(url)
            .allowRgb565(true)
            .crossfade(true)
            .placeholder(R.drawable.default_icon)
            .error(R.drawable.default_icon)
            .target(imageView)
            .listener(
                onError = { _, _ ->
                    if (expectedTag == null || imageView.tag == expectedTag) {
                        loadRemoteCoverChain(urls, imageView, index + 1, expectedTag, onExhausted)
                    }
                }
            )
            .build()
        imageLoader.enqueue(request)
    }

    suspend fun getGameIcon(lifecycleOwner: LifecycleOwner, game: Game): Bitmap {
        val request = ImageRequest.Builder(YuzuApplication.appContext)
            .data(game)
            .allowRgb565(isLowRamDevice)
            .lifecycle(lifecycleOwner)
            .error(R.drawable.default_icon)
            .build()
        val drawable = imageLoader.execute(request).drawable
            ?: androidx.core.content.ContextCompat.getDrawable(YuzuApplication.appContext, R.drawable.default_icon)!!
        val config = if (isLowRamDevice) Bitmap.Config.RGB_565 else Bitmap.Config.ARGB_8888
        return drawable.toBitmap(config = config)
    }

    suspend fun getShortcutIcon(lifecycleOwner: LifecycleOwner, game: Game): IconCompat {
        val layerDrawable = ResourcesCompat.getDrawable(
            YuzuApplication.appContext.resources,
            R.drawable.shortcut,
            null
        ) as LayerDrawable
        layerDrawable.setDrawableByLayerId(
            R.id.shortcut_foreground,
            getGameIcon(lifecycleOwner, game).toDrawable(YuzuApplication.appContext.resources)
        )
        val inset = YuzuApplication.appContext.resources
            .getDimensionPixelSize(R.dimen.icon_inset)
        layerDrawable.setLayerInset(1, inset, inset, inset, inset)
        return IconCompat.createWithAdaptiveBitmap(
            layerDrawable.toBitmap(config = Bitmap.Config.ARGB_8888)
        )
    }
}
