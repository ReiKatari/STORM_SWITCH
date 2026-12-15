// SPDX-FileCopyrightText: 2026 STORM SOFT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "storm_switch/common/storm_i18n_dict.h"

namespace StormI18n {

std::span<const StrPair> GetRuToEnTablePartA();
std::span<const StrPair> GetRuToEnTablePartB();
std::span<const StrPair> GetEnToRuTablePartA();
std::span<const StrPair> GetEnToRuTablePartB();
std::span<const MultiLangEntry> GetMultiLangTable();
std::span<const MultiLangEntry> GetMultiLangTableExtA();
std::span<const MultiLangEntry> GetMultiLangTableExtB();

const std::unordered_map<std::string_view, const char*>& GetRuToEnSvMap() {
    static const auto kMap = []() {
        const auto part_a = GetRuToEnTablePartA();
        const auto part_b = GetRuToEnTablePartB();
        std::unordered_map<std::string_view, const char*> m;
        m.reserve(part_a.size() + part_b.size());
        for (const auto& p : part_a) {
            m.emplace(p.k, p.v);
        }
        for (const auto& p : part_b) {
            m.emplace(p.k, p.v);
        }
        return m;
    }();
    return kMap;
}

const std::unordered_map<std::string_view, const char*>& GetEnToRuSvMap() {
    static const auto kMap = []() {
        const auto part_a = GetEnToRuTablePartA();
        const auto part_b = GetEnToRuTablePartB();
        std::unordered_map<std::string_view, const char*> m;
        m.reserve(part_a.size() + part_b.size());
        for (const auto& p : part_a) {
            m.emplace(p.k, p.v);
        }
        for (const auto& p : part_b) {
            m.emplace(p.k, p.v);
        }
        return m;
    }();
    return kMap;
}

const std::unordered_map<std::string_view, MultiLangEntry>& GetMultiLangSvMap() {
    static const std::unordered_map<std::string_view, MultiLangEntry> kMap = [] {
        const auto table = GetMultiLangTable();
        const auto ext_a = GetMultiLangTableExtA();
        const auto ext_b = GetMultiLangTableExtB();
        std::unordered_map<std::string_view, MultiLangEntry> m;
        m.reserve(table.size() + ext_a.size() + ext_b.size());
        for (const auto& e : table) {
            m.emplace(e.en, e);
        }
        for (const auto& e : ext_a) {
            m.emplace(e.en, e);
        }
        for (const auto& e : ext_b) {
            m.emplace(e.en, e);
        }
        return m;
    }();
    return kMap;
}

namespace {

bool StartsWithCaseInsensitive(std::string_view text, std::size_t pos, std::string_view prefix) {
    if (pos + prefix.size() > text.size()) {
        return false;
    }
    for (std::size_t i = 0; i < prefix.size(); ++i) {
        unsigned char a = static_cast<unsigned char>(text[pos + i]);
        unsigned char b = static_cast<unsigned char>(prefix[i]);
        if (a >= 'A' && a <= 'Z') {
            a = static_cast<unsigned char>(a - 'A' + 'a');
        }
        if (b >= 'A' && b <= 'Z') {
            b = static_cast<unsigned char>(b - 'A' + 'a');
        }
        if (a != b) {
            return false;
        }
    }
    return true;
}

std::size_t FindCaseInsensitive(std::string_view text, std::size_t start, std::string_view needle) {
    if (needle.empty() || start + needle.size() > text.size()) {
        return std::string_view::npos;
    }
    for (std::size_t i = start; i + needle.size() <= text.size(); ++i) {
        if (StartsWithCaseInsensitive(text, i, needle)) {
            return i;
        }
    }
    return std::string_view::npos;
}

std::size_t MatchHtmlSeparatorEntity(std::string_view text, std::size_t pos) {
    static constexpr std::string_view kEntities[] = {"&nbsp;", "&middot;", "&bull;"};
    for (const auto entity : kEntities) {
        if (StartsWithCaseInsensitive(text, pos, entity)) {
            return entity.size();
        }
    }
    return 0;
}

} // namespace

std::optional<std::string> TranslateRichTextUtf8(
    std::string_view html,
    const std::function<std::optional<std::string>(std::string_view)>& translate_plain) {
    if (html.find('<') == std::string_view::npos || html.find('>') == std::string_view::npos) {
        return std::nullopt;
    }

    std::string out;
    out.reserve(html.size() + 32);
    bool any_translated = false;

    const auto flush_text_node = [&](std::string_view seg) {
        if (seg.empty()) {
            return;
        }
        std::size_t start = 0;
        while (start < seg.size() &&
               (seg[start] == ' ' || seg[start] == '\t' || seg[start] == '\r')) {
            ++start;
        }
        std::size_t end = seg.size();
        while (end > start &&
               (seg[end - 1] == ' ' || seg[end - 1] == '\t' || seg[end - 1] == '\r')) {
            --end;
        }
        if (start < end) {
            const std::string_view core = seg.substr(start, end - start);
            if (auto translated = translate_plain(core); translated && !translated->empty()) {
                out.append(seg.substr(0, start));
                out.append(*translated);
                out.append(seg.substr(end));
                any_translated = true;
                return;
            }
        }
        out.append(seg);
    };

    std::size_t pos = 0;
    std::size_t text_start = 0;
    while (pos < html.size()) {
        const char ch = html[pos];
        if (ch == '<') {
            flush_text_node(html.substr(text_start, pos - text_start));
            if (StartsWithCaseInsensitive(html, pos, "<style")) {
                const std::size_t close_style = FindCaseInsensitive(html, pos + 6, "</style>");
                if (close_style != std::string_view::npos) {
                    const std::size_t end_pos = close_style + 8;
                    out.append(html.substr(pos, end_pos - pos));
                    pos = end_pos;
                    text_start = pos;
                    continue;
                }
            }
            const std::size_t close_gt = html.find('>', pos + 1);
            if (close_gt == std::string_view::npos) {
                out.append(html.substr(pos));
                pos = html.size();
                text_start = pos;
                break;
            }
            out.append(html.substr(pos, close_gt - pos + 1));
            pos = close_gt + 1;
            text_start = pos;
            continue;
        }
        if (ch == '\n') {
            flush_text_node(html.substr(text_start, pos - text_start));
            out.push_back('\n');
            ++pos;
            text_start = pos;
            continue;
        }
        if (ch == '&') {
            if (const std::size_t ent_len = MatchHtmlSeparatorEntity(html, pos); ent_len > 0) {
                flush_text_node(html.substr(text_start, pos - text_start));
                out.append(html.substr(pos, ent_len));
                pos += ent_len;
                text_start = pos;
                continue;
            }
        }
        ++pos;
    }
    flush_text_node(html.substr(text_start));

    if (!any_translated) {
        return std::nullopt;
    }
    return out;
}

} // namespace StormI18n
