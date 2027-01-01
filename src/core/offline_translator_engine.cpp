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

std::filesystem::path GlossaryDir() {
    return Common::FS::GetEdenPath(Common::FS::EdenPath::StormDir) / "translator_glossaries";
}

std::filesystem::path GlossaryPath(u64 title_id) {
    return GlossaryDir() / fmt::format("{:016x}.json", title_id);
}

std::filesystem::path ConfigPath() {
    return GlossaryDir() / "offline_ai_config.json";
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

bool WriteJsonAtomic(const std::filesystem::path& dst_path, const nlohmann::json& j) {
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

std::string LookupPhrase(std::string_view text, std::string_view target_lang) {
    struct Entry {
        const char* en;
        const char* ja;
        const char* ru;
        const char* de;
        const char* fr;
        const char* zh;
    };
    static constexpr Entry kDict[] = {
        {"New Game", "ニューゲーム", "Новая игра", "Neues Spiel", "Nouvelle partie", "新游戏"},
        {"Continue", "コンティニュー", "Продолжить", "Fortsetzen", "Continuer", "继续"},
        {"Load Game", "ロード", "Загрузить игру", "Spiel laden", "Charger", "读取存档"},
        {"Save Game", "セーブ", "Сохранить игру", "Spiel speichern", "Sauvegarder", "保存进度"},
        {"Settings", "設定", "Настройки", "Einstellungen", "Paramètres", "设置"},
        {"Options", "オプション", "Параметры", "Optionen", "Options", "选项"},
        {"Quit", "終了", "Выход", "Beenden", "Quitter", "退出"},
        {"Exit", "終了", "Выход", "Beenden", "Quitter", "退出"},
        {"Yes", "はい", "Да", "Ja", "Oui", "是"},
        {"No", "いいえ", "Нет", "Nein", "Non", "否"},
        {"Back", "戻る", "Назад", "Zurück", "Retour", "返回"},
        {"Next", "次へ", "Далее", "Weiter", "Suivant", "下一步"},
        {"Cancel", "キャンセル", "Отмена", "Abbrechen", "Annuler", "取消"},
        {"Confirm", "決定", "Подтвердить", "Bestätigen", "Confirmer", "确认"},
        {"Press A", "Aボタンを押す", "Нажмите A", "A drücken", "Appuyez sur A", "按 A 键"},
        {"Press any button", "いずれかのボタンを押す", "Нажмите любую кнопку", "Beliebige Taste drücken", "Appuyez sur un bouton", "按任意键"},
        {"Inventory", "持ち物", "Инвентарь", "Inventar", "Inventaire", "物品栏"},
        {"Map", "マップ", "Карта", "Karte", "Carte", "地图"},
        {"Quest", "クエスト", "Задание", "Aufgabe", "Quête", "任务"},
        {"Quests", "クエスト", "Задания", "Aufgaben", "Quêtes", "任务"},
        {"Equipment", "装備", "Снаряжение", "Ausrüstung", "Équipement", "装备"},
        {"Items", "アイテム", "Предметы", "Gegenstände", "Objets", "道具"},
        {"Skills", "スキル", "Навыки", "Fähigkeiten", "Compétences", "技能"},
        {"Status", "ステータス", "Статус", "Status", "Statut", "状态"},
        {"Party", "パーティ", "Отряд", "Gruppe", "Équipe", "队伍"},
        {"Shop", "ショップ", "Магазин", "Laden", "Boutique", "商店"},
        {"Pause", "ポーズ", "Пауза", "Pause", "Pause", "暂停"},
        {"Resume", "再開", "Продолжить", "Fortfahren", "Reprendre", "恢复"},
        {"Game Over", "ゲームオーバー", "Игра окончена", "Spiel vorbei", "Fin de partie", "游戏结束"},
        {"Victory", "勝利", "Победа", "Sieg", "Victoire", "胜利"},
        {"Loading...", "ロード中...", "Загрузка...", "Laden...", "Chargement...", "加载中..."},
        {"Audio", "サウンド", "Звук", "Audio", "Audio", "音频"},
        {"Controls", "操作", "Управление", "Steuerung", "Commandes", "控制"},
        {"Language", "言語", "Язык", "Sprache", "Langue", "语言"},
    };
    for (const auto& e : kDict) {
        if (text == e.en || text == e.ja) {
            if (target_lang.rfind("ru", 0) == 0) return e.ru;
            if (target_lang.rfind("de", 0) == 0) return e.de;
            if (target_lang.rfind("fr", 0) == 0) return e.fr;
            if (target_lang.rfind("zh", 0) == 0) return e.zh;
            return e.en;
        }
    }
    return {};
}

} // namespace

std::string OfflineTranslatorEngine::ModelsDirectoryUtf8() {
    return Common::FS::PathToUTF8String(ModelsRoot());
}

bool OfflineTranslatorEngine::IsOfflineModeEnabled() {
    std::ifstream ifs(ConfigPath());
    if (!ifs.is_open()) {
        return false;
    }
    try {
        const auto j = nlohmann::json::parse(ifs);
        return j.value("offline_mode_enabled", false);
    } catch (const std::exception&) {
        return false;
    }
}

bool OfflineTranslatorEngine::SetOfflineModeEnabled(bool enabled) {
    nlohmann::json j = nlohmann::json::object();
    j["offline_mode_enabled"] = enabled;
    return WriteJsonAtomic(ConfigPath(), j);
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
        st.active_backend_label = "ONNX PaddleOCR v4 + Local NLLB/LLM";
    } else if (st.onnx_runtime_available && st.paddle_ocr_det_present && st.paddle_ocr_rec_present) {
        st.active_backend_label = "ONNX PaddleOCR v4 + Glossary";
    } else {
        st.active_backend_label = "Local Dictionary + Contextual Glossary";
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
    return WriteJsonAtomic(GlossaryPath(title_id), j);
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
    return WriteJsonAtomic(GlossaryPath(title_id), j);
}

std::string OfflineTranslatorEngine::ApplyGlossary(u64 title_id, std::string_view text) {
    std::string out(text);
    // Apply per-game glossary first, then global glossary (title_id == 0)
    auto apply_map = [&out](const std::unordered_map<std::string, std::string>& map) {
        std::vector<std::pair<std::string, std::string>> sorted(map.begin(), map.end());
        std::sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) {
            return a.first.size() > b.first.size();
        });
        for (const auto& [src, dst] : sorted) {
            if (src.empty()) continue;
            size_t pos = 0;
            while ((pos = out.find(src, pos)) != std::string::npos) {
                out.replace(pos, src.size(), dst);
                pos += dst.size();
            }
        }
    };
    if (title_id != 0) {
        apply_map(LoadGlossary(title_id));
    }
    apply_map(LoadGlossary(0));
    return out;
}

std::string OfflineTranslatorEngine::TranslateOfflineFallback(u64 title_id,
                                                              std::string_view source_text,
                                                              std::string_view target_lang) {
    // 1. Check exact dictionary match first (before glossary alters structure)
    const std::string direct = LookupPhrase(source_text, target_lang);
    if (!direct.empty()) {
        return ApplyGlossary(title_id, direct);
    }
    // 2. Apply user per-game + global glossary replacements
    return ApplyGlossary(title_id, source_text);
}

FontStyleMetrics OfflineTranslatorEngine::EstimateFontStyle(const u8* rgba_data, int width,
                                                            int height, int stride_bytes) {
    FontStyleMetrics m{};
    if (!rgba_data || width <= 4 || height <= 4 || stride_bytes < width * 4) {
        return m;
    }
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
