// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "common/common_types.h"

class QLabel;
class QTextEdit;
class QWidget;

namespace OfflineTranslatorHelper {

/// Shows the Offline AI model probe status (ONNX PaddleOCR + NLLB/LLM) and per-game glossary editor.
void ShowOfflineAiGlossaryDialog(QWidget* parent, u64 title_id);

/// Applies offline mode or fallback dictionary+glossary directly into the translator UI widgets.
bool TryOfflineTranslate(u64 title_id, const QString& text, const QString& tgt_lang,
                         QTextEdit* out_edit, QLabel* status_lbl, bool force_fallback);

} // namespace OfflineTranslatorHelper
