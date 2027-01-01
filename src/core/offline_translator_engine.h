// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "common/common_types.h"

namespace Core {

struct OfflineAiStatus {
    bool onnx_runtime_available{false};
    bool paddle_ocr_det_present{false};
    bool paddle_ocr_rec_present{false};
    bool local_nllb_or_llm_present{false};
    std::string active_backend_label;
};

struct FontStyleMetrics {
    u32 fg_rgb{0xFFFFFFU};
    u32 outline_rgb{0x000000U};
    u32 bg_rgb{0x111827U};
    u8 bg_alpha{200};
    int suggested_pt{14};
};

class OfflineTranslatorEngine {
public:
    [[nodiscard]] static OfflineAiStatus ProbeLocalModels();
    [[nodiscard]] static std::string ModelsDirectoryUtf8();

    [[nodiscard]] static bool IsOfflineModeEnabled();
    static bool SetOfflineModeEnabled(bool enabled);

    [[nodiscard]] static std::unordered_map<std::string, std::string> LoadGlossary(u64 title_id);
    static bool SaveGlossaryTerm(u64 title_id, std::string_view src, std::string_view dst);
    static bool DeleteGlossaryTerm(u64 title_id, std::string_view src);

    [[nodiscard]] static std::string ApplyGlossary(u64 title_id, std::string_view text);
    [[nodiscard]] static std::string TranslateOfflineFallback(u64 title_id,
                                                              std::string_view source_text,
                                                              std::string_view target_lang);

    [[nodiscard]] static FontStyleMetrics EstimateFontStyle(const u8* rgba_data, int width,
                                                            int height, int stride_bytes);
};

} // namespace Core
