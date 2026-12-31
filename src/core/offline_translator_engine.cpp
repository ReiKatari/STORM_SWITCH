// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/offline_translator_engine.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <system_error>

#include <fmt/format.h>
#include <nlohmann/json.hpp>

#include "common/dynamic_library.h"
#include "common/fs/fs.h"
#include "common/fs/path_util.h"

namespace Core {
namespace {

std::filesystem::path ModelsRoot() {
    return Common::FS::GetEdenPath(Common::FS::EdenPath::StormDir) / "ai_models";
}

std::filesystem::path GlossaryPath(u64 title_id) {
    return Common::FS::GetEdenPath(Common::FS::EdenPath::StormDir) / "translator_glossaries" /
           fmt::format("{:016x}.json", title_id);
}

bool TryLoadOnnxRuntime() {
#ifdef _WIN32
    const auto local = ModelsRoot() / "onnxruntime" / "onnxruntime.dll";
    Common::DynamicLibrary lib;
    if (std::filesystem::is_regular_file(local) && lib.Open(local.string().c_str())) {
        return true;
    }
    return lib.Open("onnxruntime.dll");
#else
    const auto local = ModelsRoot() / "onnxruntime" / "libonnxruntime.so";
    Common::DynamicLibrary lib;
    if (std::filesystem::is_regular_file(local) && lib.Open(local.string().c_str())) {
        return true;
    }
    return lib.Open("libonnxruntime.so");
#endif
}

u32 PackRgb(int r, int g, int b) noexcept {
    return (static_cast<u32>(std::clamp(r, 0, 255)) << 16) |
           (static_cast<u32>(std::clamp(g, 0, 255)) << 8) |
           static_cast<u32>(std::clamp(b, 0, 255));
}

} // namespace

std::string OfflineTranslatorEngine::ModelsDirectoryUtf8() {
    return Common::FS::PathToUTF8String(ModelsRoot());
}

OfflineAiStatus OfflineTranslatorEngine::ProbeLocalModels() {
    OfflineAiStatus st{};
    std::error_code ec;
    const auto root = ModelsRoot();
    st.onnx_runtime_available = TryLoadOnnxRuntime();
    st.paddle_ocr_det_present =
        std::filesystem::is_regular_file(root / "paddle_ocr" / "det.onnx", ec) && !ec;
    ec.clear();
    st.paddle_ocr_rec_present =
        std::filesystem::is_regular_file(root / "paddle_ocr" / "rec.onnx", ec) && !ec;
    ec.clear();
    st.local_nllb_or_llm_present =
        (std::filesystem::is_regular_file(root / "nllb" / "nllb_int8.onnx", ec) && !ec) ||
        (std::filesystem::is_regular_file(root / "llm" / "local_mt.gguf", ec) && !ec);

    if (st.onnx_runtime_available && st.paddle_ocr_det_present && st.paddle_ocr_rec_present &&
        st.local_nllb_or_llm_present) {
        st.active_backend_label = "ONNX PaddleOCR v4 + Local NLLB/LLM (100% Offline)";
    } else if (st.onnx_runtime_available && st.paddle_ocr_det_present && st.paddle_ocr_rec_present) {
        st.active_backend_label = "ONNX PaddleOCR v4 + Offline Glossary";
    } else {
        st.active_backend_label = "Built-in Local OCR + Contextual Glossary (Install ONNX models in ai_models/)";
    }
    return st;
}

std::unordered_map<std::string, std::string> OfflineTranslatorEngine::LoadGlossary(u64 title_id) {
    std::unordered_map<std::string, std::string> map;
    std::ifstream ifs(GlossaryPath(title_id));
    if (!ifs.is_open()) {
        return map;
    }
    try {
        const auto j = nlohmann::json::parse(ifs);
        if (j.is_object()) {
            for (const auto& [k, v] : j.items()) {
                if (v.is_string()) {
                    map.emplace(k, v.get<std::string>());
                }
            }
        }
    } catch (const std::exception&) {
        return {};
    }
    return map;
}

bool OfflineTranslatorEngine::SaveGlossaryTerm(u64 title_id, std::string_view src,
                                               std::string_view dst) {
    if (src.empty()) {
        return false;
    }
    auto map = LoadGlossary(title_id);
    map[std::string(src)] = std::string(dst);
    nlohmann::json j = nlohmann::json::object();
    for (const auto& [k, v] : map) {
        j[k] = v;
    }
    const auto dst_path = GlossaryPath(title_id);
    void(Common::FS::CreateParentDirs(dst_path));
    auto tmp = dst_path;
    tmp += ".tmp";
    std::ofstream ofs(tmp, std::ios::trunc);
    if (!ofs.is_open()) {
        return false;
    }
    ofs << j.dump(2);
    ofs.flush();
    ofs.close();
    std::error_code ec;
    std::filesystem::rename(tmp, dst_path, ec);
    if (ec) {
        std::filesystem::remove(dst_path, ec);
        ec.clear();
        std::filesystem::rename(tmp, dst_path, ec);
    }
    return !ec;
}

bool OfflineTranslatorEngine::DeleteGlossaryTerm(u64 title_id, std::string_view src) {
    auto map = LoadGlossary(title_id);
    if (map.erase(std::string(src)) == 0) {
        return false;
    }
    nlohmann::json j = nlohmann::json::object();
    for (const auto& [k, v] : map) {
        j[k] = v;
    }
    const auto dst_path = GlossaryPath(title_id);
    std::ofstream ofs(dst_path, std::ios::trunc);
    if (!ofs.is_open()) {
        return false;
    }
    ofs << j.dump(2);
    return true;
}

std::string OfflineTranslatorEngine::ApplyGlossary(u64 title_id, std::string_view text) {
    std::string out(text);
    const auto map = LoadGlossary(title_id);
    for (const auto& [src, dst] : map) {
        if (src.empty()) continue;
        size_t pos = 0;
        while ((pos = out.find(src, pos)) != std::string::npos) {
            out.replace(pos, src.size(), dst);
            pos += dst.size();
        }
    }
    return out;
}

std::string OfflineTranslatorEngine::TranslateOfflineFallback(u64 title_id,
                                                              std::string_view source_text,
                                                              std::string_view target_lang) {
    std::string res = ApplyGlossary(title_id, source_text);
    if (target_lang == "ru" || target_lang == "ru_RU") {
        // Common built-in UI/menu fallback glossary when offline NLLB model is not installed.
        static constexpr std::pair<const char*, const char*> kDict[] = {
            {"New Game", "Новая игра"},
            {"Continue", "Продолжить"},
            {"Load Game", "Загрузить игру"},
            {"Save Game", "Сохранить игру"},
            {"Settings", "Настройки"},
            {"Options", "Параметры"},
            {"Quit", "Выход"},
            {"Press A", "Нажмите A"},
            {"Press any button", "Нажмите любую кнопку"},
            {"Inventory", "Инвентарь"},
            {"Map", "Карта"},
            {"Quest", "Задание"},
        };
        for (const auto& [en, ru] : kDict) {
            if (res == en) {
                return ru;
            }
        }
    }
    return res;
}

FontStyleMetrics OfflineTranslatorEngine::EstimateFontStyle(const u8* rgba_data, int width,
                                                            int height, int stride_bytes) {
    FontStyleMetrics m{};
    if (!rgba_data || width <= 4 || height <= 4 || stride_bytes < width * 4) {
        return m;
    }
    // Sample edge border pixels for background color and bright/dark outliers for text foreground.
    u64 bg_r = 0, bg_g = 0, bg_b = 0, bg_n = 0;
    u64 fg_r = 0, fg_g = 0, fg_b = 0, fg_n = 0;
    int step_x = (std::max)(1, width / 24);
    int step_y = (std::max)(1, height / 12);

    for (int x = 0; x < width; x += step_x) {
        for (int y : {0, height - 1}) {
            const u8* px = rgba_data + y * stride_bytes + x * 4;
            bg_r += px[0]; bg_g += px[1]; bg_b += px[2]; ++bg_n;
        }
    }
    const int br = bg_n ? static_cast<int>(bg_r / bg_n) : 17;
    const int bg = bg_n ? static_cast<int>(bg_g / bg_n) : 24;
    const int bb = bg_n ? static_cast<int>(bg_b / bg_n) : 39;
    const int bg_lum = (br * 299 + bg * 587 + bb * 114) / 1000;

    for (int y = step_y; y < height - step_y; y += step_y) {
        for (int x = step_x; x < width - step_x; x += step_x) {
            const u8* px = rgba_data + y * stride_bytes + x * 4;
            const int lum = (px[0] * 299 + px[1] * 587 + px[2] * 114) / 1000;
            if (std::abs(lum - bg_lum) >= 90) {
                fg_r += px[0]; fg_g += px[1]; fg_b += px[2]; ++fg_n;
            }
        }
    }
    m.bg_rgb = PackRgb(br, bg, bb);
    if (fg_n > 0) {
        m.fg_rgb = PackRgb(static_cast<int>(fg_r / fg_n),
                           static_cast<int>(fg_g / fg_n),
                           static_cast<int>(fg_b / fg_n));
    } else {
        m.fg_rgb = bg_lum > 140 ? 0x111827U : 0xFFFFFFU;
    }
    m.outline_rgb = bg_lum > 140 ? 0xFFFFFFU : 0x000000U;
    m.suggested_pt = std::clamp(height / 3, 11, 28);
    return m;
}

} // namespace Core
