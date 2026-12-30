// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.translator.ocr

import android.graphics.Bitmap
import android.graphics.Color
import android.graphics.RectF
import com.google.mlkit.vision.common.InputImage
import com.google.mlkit.vision.text.Text
import com.google.mlkit.vision.text.TextRecognition
import com.google.mlkit.vision.text.TextRecognizer
import com.google.mlkit.vision.text.chinese.ChineseTextRecognizerOptions
import com.google.mlkit.vision.text.japanese.JapaneseTextRecognizerOptions
import com.google.mlkit.vision.text.korean.KoreanTextRecognizerOptions
import com.google.mlkit.vision.text.latin.TextRecognizerOptions
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.suspendCancellableCoroutine
import kotlinx.coroutines.withContext
import org.yuzu.yuzu_emu.translator.model.TranslatedTextBlock
import org.yuzu.yuzu_emu.translator.model.TranslationRegion
import org.yuzu.yuzu_emu.utils.MemoryUtil
import java.util.Collections
import java.util.WeakHashMap
import java.util.concurrent.atomic.AtomicInteger
import kotlin.coroutines.resumeWithException
import kotlin.math.roundToInt

class GameTextRecognizer {

    companion object {
        private val activeInstances = Collections.synchronizedSet(
            Collections.newSetFromMap(WeakHashMap<GameTextRecognizer, Boolean>())
        )

        fun closeAllIdle() {
            val snapshot = synchronized(activeInstances) { activeInstances.toList() }
            for (instance in snapshot) {
                if (instance.inFlightCalls.get() == 0) {
                    runCatching { instance.close() }
                }
            }
        }
    }

    init {
        activeInstances.add(this)
    }

    private val inFlightCalls = AtomicInteger(0)

    var lastOcrError: String? = null
        private set

    private var _latinRecognizer: TextRecognizer? = null
    private var _japaneseRecognizer: TextRecognizer? = null
    private var _chineseRecognizer: TextRecognizer? = null
    private var _koreanRecognizer: TextRecognizer? = null

    private val latinRecognizer: TextRecognizer
        get() = _latinRecognizer ?: TextRecognition.getClient(TextRecognizerOptions.DEFAULT_OPTIONS).also { _latinRecognizer = it }

    private val japaneseRecognizer: TextRecognizer
        get() = _japaneseRecognizer ?: TextRecognition.getClient(JapaneseTextRecognizerOptions.Builder().build()).also { _japaneseRecognizer = it }

    private val chineseRecognizer: TextRecognizer
        get() = _chineseRecognizer ?: TextRecognition.getClient(ChineseTextRecognizerOptions.Builder().build()).also { _chineseRecognizer = it }

    private val koreanRecognizer: TextRecognizer
        get() = _koreanRecognizer ?: TextRecognition.getClient(KoreanTextRecognizerOptions.Builder().build()).also { _koreanRecognizer = it }

    fun close() {
        runCatching { _latinRecognizer?.close() }
        runCatching { _japaneseRecognizer?.close() }
        runCatching { _chineseRecognizer?.close() }
        runCatching { _koreanRecognizer?.close() }
        _latinRecognizer = null
        _japaneseRecognizer = null
        _chineseRecognizer = null
        _koreanRecognizer = null
    }

    suspend fun recognizeTextBlocks(
        bitmap: Bitmap,
        sourceLang: String,
        regions: List<TranslationRegion> = emptyList()
    ): List<TranslatedTextBlock> = withContext(Dispatchers.Default) {
        inFlightCalls.incrementAndGet()
        lastOcrError = null
        val safeBitmap = ensureSoftwareBitmap(bitmap)
        val shouldRecycleSafeCopy = (safeBitmap !== bitmap)
        try {
            if (regions.isNotEmpty()) {
                val allRegionBlocks = mutableListOf<TranslatedTextBlock>()
                val imgW = safeBitmap.width
                val imgH = safeBitmap.height

                for (region in regions) {
                    val leftPx = (region.rect.left * imgW).toInt().coerceIn(0, imgW - 1)
                    val topPx = (region.rect.top * imgH).toInt().coerceIn(0, imgH - 1)
                    val rightPx = (region.rect.right * imgW).toInt().coerceIn(leftPx + 1, imgW)
                    val bottomPx = (region.rect.bottom * imgH).toInt().coerceIn(topPx + 1, imgH)

                    val cropW = rightPx - leftPx
                    val cropH = bottomPx - topPx
                    if (cropW < 6 || cropH < 6) continue

                    val cropBitmap = try {
                        Bitmap.createBitmap(safeBitmap, leftPx, topPx, cropW, cropH)
                    } catch (err: Exception) {
                        org.yuzu.yuzu_emu.utils.Log.warning("[GameTextRecognizer] ${err.message ?: "error"}")
                        null
                    } ?: continue

                    val localBlocks = try {
                        recognizeWithMultiPass(cropBitmap, sourceLang)
                    } finally {
                        if (!cropBitmap.isRecycled) {
                            cropBitmap.recycle()
                        }
                    }

                    val regionWidthRel = region.rect.width()
                    val regionHeightRel = region.rect.height()

                    for (lb in localBlocks) {
                        val globalBox = RectF(
                            region.rect.left + lb.boundingBox.left * regionWidthRel,
                            region.rect.top + lb.boundingBox.top * regionHeightRel,
                            region.rect.left + lb.boundingBox.right * regionWidthRel,
                            region.rect.top + lb.boundingBox.bottom * regionHeightRel
                        )
                        allRegionBlocks.add(lb.copy(boundingBox = globalBox))
                    }
                }

                if (allRegionBlocks.isNotEmpty()) {
                    return@withContext allRegionBlocks
                }
            }

            recognizeWithMultiPass(safeBitmap, sourceLang)
        } finally {
            if (shouldRecycleSafeCopy && !safeBitmap.isRecycled) {
                safeBitmap.recycle()
            }
            inFlightCalls.decrementAndGet()
        }
    }

    private suspend fun recognizeWithMultiPass(
        bitmap: Bitmap,
        sourceLang: String
    ): List<TranslatedTextBlock> {
        val recognizer = getRecognizerForLang(sourceLang)
        val pass1 = runOcr(recognizer, bitmap)
        if (pass1.textBlocks.isNotEmpty()) {
            return convertMlKitBlocks(pass1, bitmap)
        }

        // Pass 2: Cap OCR upscale on <= 4.5 GB RAM devices (1.0f for large frames, 1.5f for small crops)
        val isLowRam = MemoryUtil.isLowRamDevice(4.5)
        val scaleFactor = if (isLowRam) {
            if (bitmap.width <= 640 && bitmap.height <= 480) 1.5f else 1.0f
        } else {
            2.0f
        }
        if (scaleFactor <= 1.0f) {
            return emptyList()
        }

        val targetW = (bitmap.width * scaleFactor).roundToInt().coerceAtLeast(1)
        val targetH = (bitmap.height * scaleFactor).roundToInt().coerceAtLeast(1)
        val upscaled = try {
            Bitmap.createScaledBitmap(bitmap, targetW, targetH, true)
        } catch (err: Exception) {
            org.yuzu.yuzu_emu.utils.Log.warning("[GameTextRecognizer] ${err.message ?: "error"}")
            null
        }

        if (upscaled != null) {
            try {
                val pass2 = runOcr(recognizer, upscaled)
                val result = convertMlKitBlocks(pass2, upscaled)
                if (result.isNotEmpty()) return result
            } finally {
                if (upscaled !== bitmap && !upscaled.isRecycled) {
                    upscaled.recycle()
                }
            }
        }

        return emptyList()
    }

    private fun getRecognizerForLang(sourceLang: String): TextRecognizer {
        return when (sourceLang.lowercase()) {
            "ja", "jpn", "japanese" -> japaneseRecognizer
            "zh", "zho", "chi", "chinese", "zh-cn", "zh-tw" -> chineseRecognizer
            "ko", "kor", "korean" -> koreanRecognizer
            else -> latinRecognizer
        }
    }

    private suspend fun runOcr(recognizer: TextRecognizer, bitmap: Bitmap): Text {
        val inputImage = InputImage.fromBitmap(bitmap, 0)
        return suspendCancellableCoroutine { cont ->
            recognizer.process(inputImage)
                .addOnSuccessListener { text ->
                    cont.resume(text, null)
                }
                .addOnFailureListener { e ->
                    lastOcrError = e.message
                    cont.resumeWithException(e)
                }
        }
    }

    private fun convertMlKitBlocks(mlKitText: Text, sourceBitmap: Bitmap): List<TranslatedTextBlock> {
        val width = sourceBitmap.width.toFloat()
        val height = sourceBitmap.height.toFloat()
        if (width <= 0 || height <= 0) return emptyList()

        val results = mutableListOf<TranslatedTextBlock>()

        for (block in mlKitText.textBlocks) {
            val blockBox = block.boundingBox ?: continue
            val rawText = block.text.trim()
            if (rawText.isBlank()) continue

            val relBox = RectF(
                (blockBox.left / width).coerceIn(0f, 1f),
                (blockBox.top / height).coerceIn(0f, 1f),
                (blockBox.right / width).coerceIn(0f, 1f),
                (blockBox.bottom / height).coerceIn(0f, 1f)
            )

            val (bgColor, textColor) = sampleColors(sourceBitmap, blockBox)

            results.add(
                TranslatedTextBlock(
                    originalText = rawText,
                    translatedText = "",
                    boundingBox = relBox,
                    backgroundColor = bgColor,
                    textColor = textColor
                )
            )
        }

        return results
    }

    private fun sampleColors(bitmap: Bitmap, box: android.graphics.Rect): Pair<Int, Int> {
        return try {
            val cx = (box.centerX()).coerceIn(0, bitmap.width - 1)
            val cy = (box.centerY()).coerceIn(0, bitmap.height - 1)
            val bg = bitmap.getPixel(cx, cy)
            val r = Color.red(bg)
            val g = Color.green(bg)
            val b = Color.blue(bg)
            val lum = 0.299 * r + 0.587 * g + 0.114 * b
            val textCol = if (lum > 128) Color.BLACK else Color.WHITE
            Pair(bg, textCol)
        } catch (_: Exception) {
            Pair(Color.argb(220, 15, 23, 42), Color.WHITE)
        }
    }

    private fun ensureSoftwareBitmap(bitmap: Bitmap): Bitmap {
        return if (bitmap.config == Bitmap.Config.HARDWARE || !bitmap.isMutable) {
            bitmap.copy(Bitmap.Config.ARGB_8888, false)
        } else {
            bitmap
        }
    }
}
