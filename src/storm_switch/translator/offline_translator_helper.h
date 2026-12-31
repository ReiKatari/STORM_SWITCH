// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "common/common_types.h"

class QWidget;

namespace OfflineTranslatorHelper {

/// Shows the Offline AI model probe status (ONNX PaddleOCR + NLLB/LLM) and per-game glossary editor.
void ShowOfflineAiGlossaryDialog(QWidget* parent, u64 title_id);

} // namespace OfflineTranslatorHelper
