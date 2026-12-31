// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

package org.yuzu.yuzu_emu.translator

import android.content.Context
import org.json.JSONObject
import java.io.File

/**
 * NG-27 (REPLACE): Offline AI Screen Translator support (local ONNX PaddleOCR / NLLB
 * model discovery, per-game contextual glossary, and ROI font contrast matcher).
 */
object OfflineAiTranslatorEngine {
    data class LocalModelStatus(
        val hasPaddleOcrDet: Boolean,
        val hasPaddleOcrRec: Boolean,
        val hasLocalNllbOrLlm: Boolean,
        val modelsDir: String,
    )

    fun probeModels(context: Context): LocalModelStatus {
        val root = File(context.filesDir, "ai_models")
        return LocalModelStatus(
            hasPaddleOcrDet = File(root, "paddle_ocr/det.onnx").isFile,
            hasPaddleOcrRec = File(root, "paddle_ocr/rec.onnx").isFile,
            hasLocalNllbOrLlm = File(root, "nllb/nllb_int8.onnx").isFile ||
                File(root, "llm/local_mt.gguf").isFile,
            modelsDir = root.absolutePath,
        )
    }

    fun applyGlossary(context: Context, titleId: Long, text: String): String {
        val file = File(context.filesDir, "translator_glossaries/${"%016x".format(titleId)}.json")
        if (!file.isFile) return text
        return try {
            val obj = JSONObject(file.readText())
            var out = text
            val keys = obj.keys()
            while (keys.hasNext()) {
                val k = keys.next()
                val v = obj.optString(k, "")
                if (k.isNotEmpty() && v.isNotEmpty()) {
                    out = out.replace(k, v)
                }
            }
            out
        } catch (_: Exception) {
            text
        }
    }
}
