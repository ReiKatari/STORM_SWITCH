// SPDX-FileCopyrightText: 2026 STORM SOFT
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstring>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <QLocale>
#include <QString>

namespace StormI18n {

struct StrPair {
    const char* k;
    const char* v;
};

struct MultiLangEntry {
    const char* en = nullptr;
    const char* ru = nullptr;
    const char* de = nullptr;
    const char* fr = nullptr;
    const char* es = nullptr;
    const char* zh = nullptr;
    const char* ja = nullptr;
    const char* ar = nullptr;
    const char* it = nullptr;
    const char* pt = nullptr;
    const char* ko = nullptr;
    const char* hi = nullptr;
};

const std::unordered_map<std::string_view, const char*>& GetRuToEnSvMap();
const std::unordered_map<std::string_view, const char*>& GetEnToRuSvMap();
const std::unordered_map<std::string_view, MultiLangEntry>& GetMultiLangSvMap();

// L-08: Tag-aware rich-text translator that translates plain text nodes while preserving
// all HTML tags, <style> blocks, inline CSS attributes, and entities (&nbsp;, &middot;, &bull;).
// Any markup change in Qt .ui or C++ rich text never invalidates dictionary keys.
std::optional<std::string> TranslateRichTextUtf8(
    std::string_view html,
    const std::function<std::optional<std::string>(std::string_view)>& translate_plain);

inline QString LookupMultiLangSv(std::string_view en_sv, const std::string& lang) {
    const auto& mmap = GetMultiLangSvMap();
    auto it = mmap.find(en_sv);
    if (it == mmap.end()) {
        return {};
    }
    const auto& e = it->second;
    if (lang.rfind("ru", 0) == 0 && e.ru && e.ru[0]) return QString::fromUtf8(e.ru);
    if (lang.rfind("de", 0) == 0 && e.de && e.de[0]) return QString::fromUtf8(e.de);
    if (lang.rfind("fr", 0) == 0 && e.fr && e.fr[0]) return QString::fromUtf8(e.fr);
    if (lang.rfind("es", 0) == 0 && e.es && e.es[0]) return QString::fromUtf8(e.es);
    if (lang.rfind("it", 0) == 0 && e.it && e.it[0]) return QString::fromUtf8(e.it);
    if (lang.rfind("pt", 0) == 0 && e.pt && e.pt[0]) return QString::fromUtf8(e.pt);
    if (lang.rfind("zh", 0) == 0 && e.zh && e.zh[0]) return QString::fromUtf8(e.zh);
    if (lang.rfind("ja", 0) == 0 && e.ja && e.ja[0]) return QString::fromUtf8(e.ja);
    if (lang.rfind("ko", 0) == 0 && e.ko && e.ko[0]) return QString::fromUtf8(e.ko);
    if (lang.rfind("hi", 0) == 0 && e.hi && e.hi[0]) return QString::fromUtf8(e.hi);
    if (lang.rfind("ar", 0) == 0 && e.ar && e.ar[0]) return QString::fromUtf8(e.ar);
    return {};
}

inline QString LookupMultiLang(const QString& en_key, const std::string& lang) {
    const QByteArray utf8 = en_key.toUtf8();
    return LookupMultiLangSv(std::string_view(utf8.constData(), static_cast<size_t>(utf8.size())), lang);
}

inline QString LookupEnToRu(std::string_view en_sv) {
    const auto& mmap = GetMultiLangSvMap();
    auto it = mmap.find(en_sv);
    if (it != mmap.end() && it->second.ru && it->second.ru[0]) {
        return QString::fromUtf8(it->second.ru);
    }
    const auto& en2ru = GetEnToRuSvMap();
    auto it2 = en2ru.find(en_sv);
    if (it2 != en2ru.end() && it2->second && it2->second[0]) {
        return QString::fromUtf8(it2->second);
    }
    return {};
}

inline const char* LookupRuToEn(std::string_view ru_sv) {
    static const std::unordered_map<std::string_view, const char*> kRuToEn = [] {
        std::unordered_map<std::string_view, const char*> m;
        const auto& ru2en = GetRuToEnSvMap();
        m.reserve(ru2en.size() + 2000);
        for (const auto& [ru_k, en_v] : ru2en) {
            m.emplace(ru_k, en_v);
        }
        const auto& mmap = GetMultiLangSvMap();
        for (const auto& [en_k, entry] : mmap) {
            if (entry.ru && entry.ru[0]) {
                m.emplace(entry.ru, entry.en);
            }
        }
        return m;
    }();
    auto it = kRuToEn.find(ru_sv);
    return it != kRuToEn.end() ? it->second : nullptr;
}

} // namespace StormI18n
