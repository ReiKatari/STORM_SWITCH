// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <algorithm>
#include <QJsonArray>
#include <QJsonObject>
#include <QMap>
#include <QRegularExpression>
#include <QString>
#include <QStringList>

namespace StormSgw {

inline QString NormalizeUnicodeDashesAscii(QString value) {
    value.replace(QChar(0x2012), QLatin1Char('-'));
    value.replace(QChar(0x2013), QLatin1Char('-'));
    value.replace(QChar(0x2014), QLatin1Char('-'));
    value.replace(QChar(0x2015), QLatin1Char('-'));
    value.replace(QChar(0xA789), QLatin1Char('-'));
    return value;
}

inline QString NormalizeRuTagInTitle(const QString& input) {
    if (input.isEmpty()) {
        return input;
    }
    static const QRegularExpression bracket_rx(QStringLiteral(R"(\[([^\]\r\n]+)\])"));
    static const QRegularExpression mod_word_rx(QStringLiteral(R"(\bmod\b)"),
                                                QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression ru_word_rx(QStringLiteral(R"(\bru\b)"),
                                               QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression mod_dash_rx(QStringLiteral(R"(\s*-\s*)"));
    static const QRegularExpression ws_rx(QStringLiteral(R"(\s+)"));

    QString out;
    out.reserve(input.size() + 8);
    qsizetype last_pos = 0;
    auto it = bracket_rx.globalMatch(input);
    while (it.hasNext()) {
        const auto m = it.next();
        out.append(input.mid(last_pos, m.capturedStart() - last_pos));
        const QString inner_raw = m.captured(1);
        const QString inner_trim = inner_raw.trimmed();
        if (inner_trim.compare(QStringLiteral("RU"), Qt::CaseInsensitive) == 0) {
            out.append(QStringLiteral("[RUS]"));
        } else if (mod_word_rx.match(inner_trim).hasMatch()) {
            QString inner = NormalizeUnicodeDashesAscii(inner_trim);
            inner.replace(mod_dash_rx, QStringLiteral(" - "));
            inner.replace(ws_rx, QStringLiteral(" "));
            inner.replace(ru_word_rx, QStringLiteral("RUS"));
            out.append(QLatin1Char('['));
            out.append(inner.trimmed());
            out.append(QLatin1Char(']'));
        } else {
            out.append(m.captured(0));
        }
        last_pos = m.capturedEnd();
    }
    out.append(input.mid(last_pos));
    return out;
}

inline QString CleanModLangTag(const QString& raw) {
    QString s = NormalizeUnicodeDashesAscii(raw).trimmed();
    while (s.startsWith(QLatin1Char('[')) && s.endsWith(QLatin1Char(']')) && s.size() >= 2) {
        s = s.mid(1, s.size() - 2).trimmed();
    }
    s.remove(QLatin1Char('['));
    s.remove(QLatin1Char(']'));
    static const QRegularExpression ws_rx(QStringLiteral(R"(\s+)"));
    s.replace(ws_rx, QStringLiteral(" "));
    s = s.trimmed();
    if (s.isEmpty()) {
        return {};
    }

    static const QRegularExpression mod_exact_rx(
        QStringLiteral(R"(^mod$)"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression mod_prefix_rx(
        QStringLiteral(R"(^mod(?:\s*-\s*|\s+)(.+)$)"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression mod_word_rx(
        QStringLiteral(R"(\bmod\b)"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression dash_rx(QStringLiteral(R"(\s*-\s*)"));
    static const QRegularExpression ru_rx(
        QStringLiteral(R"(\b(?:ru|rus)\b)"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression eng_rx(
        QStringLiteral(R"(\beng\b)"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression m_prefix_rx(
        QStringLiteral(R"(\bm\.\s*(?=(?:RUS|ENG)\b))"), QRegularExpression::CaseInsensitiveOption);

    if (mod_exact_rx.match(s).hasMatch()) {
        return QStringLiteral("MOD");
    }
    const auto m = mod_prefix_rx.match(s);
    if (m.hasMatch()) {
        QString body = m.captured(1).trimmed();
        body.replace(dash_rx, QStringLiteral(" - "));
        body.replace(ru_rx, QStringLiteral("RUS"));
        body.replace(eng_rx, QStringLiteral("ENG"));
        body.replace(m_prefix_rx, QStringLiteral("M. "));
        body.replace(ws_rx, QStringLiteral(" "));
        body = body.trimmed();
        if (body.isEmpty()) {
            return QStringLiteral("MOD");
        }
        return QStringLiteral("MOD - %1").arg(body);
    }
    if (mod_word_rx.match(s).hasMatch() && s.contains(QLatin1Char('-'))) {
        s.replace(mod_word_rx, QStringLiteral("MOD"));
        s.replace(dash_rx, QStringLiteral(" - "));
        s.replace(ru_rx, QStringLiteral("RUS"));
        s.replace(eng_rx, QStringLiteral("ENG"));
        s.replace(m_prefix_rx, QStringLiteral("M. "));
        s.replace(ws_rx, QStringLiteral(" "));
        return s.trimmed();
    }
    return {};
}

inline bool IsModLanguageTag(const QString& raw) {
    return !CleanModLangTag(raw).isEmpty();
}

inline QString NormalizeLanguageToken(const QString& raw) {
    QString s = NormalizeUnicodeDashesAscii(raw).trimmed();
    while (s.startsWith(QLatin1Char('[')) && s.endsWith(QLatin1Char(']')) && s.size() >= 2) {
        s = s.mid(1, s.size() - 2).trimmed();
    }
    s.remove(QLatin1Char('['));
    s.remove(QLatin1Char(']'));
    static const QRegularExpression ws_rx(QStringLiteral(R"(\s+)"));
    s.replace(ws_rx, QStringLiteral(" "));
    s = s.trimmed();
    if (s.isEmpty()) {
        return {};
    }

    const QString mod_clean = CleanModLangTag(s);
    if (!mod_clean.isEmpty()) {
        return mod_clean;
    }
    const QString upper = s.toUpper();
    if (upper == QStringLiteral("RU") || upper == QStringLiteral("RUS")) {
        return QStringLiteral("RUS");
    }
    if (upper == QStringLiteral("EN") || upper == QStringLiteral("ENG")) {
        return QStringLiteral("ENG");
    }
    if (upper == QStringLiteral("MULTI")) {
        return QStringLiteral("Multi");
    }
    if (s.size() >= 2 && s.size() <= 3 && s.toLower() != upper) {
        bool all_ascii_alpha = true;
        for (const QChar ch : s) {
            if (!((ch >= QLatin1Char('a') && ch <= QLatin1Char('z')) ||
                  (ch >= QLatin1Char('A') && ch <= QLatin1Char('Z')))) {
                all_ascii_alpha = false;
                break;
            }
        }
        if (all_ascii_alpha) {
            return upper;
        }
    }
    return s;
}

inline QStringList NormalizeTextLangs(const QStringList& raw_langs, const QString& title = {},
                                      const QString& final_title = {}, const QString& file_name = {}) {
    QStringList official_langs;
    QStringList mod_langs;
    bool has_official_rus = false;
    bool has_eng = false;

    auto add_token = [&](const QString& candidate) {
        const QString norm = NormalizeLanguageToken(candidate);
        if (norm.isEmpty()) {
            return;
        }
        if (IsModLanguageTag(norm)) {
            if (!mod_langs.contains(norm, Qt::CaseInsensitive)) {
                mod_langs.append(norm);
            }
            return;
        }
        if (norm.compare(QStringLiteral("RUS"), Qt::CaseInsensitive) == 0) {
            has_official_rus = true;
        } else if (norm.compare(QStringLiteral("ENG"), Qt::CaseInsensitive) == 0) {
            has_eng = true;
        }
        if (!official_langs.contains(norm, Qt::CaseInsensitive)) {
            official_langs.append(norm);
        }
    };

    static const QRegularExpression mod_start_rx(
        QStringLiteral(R"(^mod\b)"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression lang_tag_rx(
        QStringLiteral(R"(^(?:ru|rus|en|eng)$)"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression bracket_rx(QStringLiteral(R"(\[([^\]\r\n]+)\])"));

    auto add_structured_segment = [&](const QString& seg, bool strict_official_only) {
        const QString trimmed = NormalizeUnicodeDashesAscii(seg).trimmed();
        if (trimmed.isEmpty()) {
            return;
        }
        if (mod_start_rx.match(trimmed).hasMatch()) {
            add_token(trimmed);
            return;
        }
        if (trimmed.contains(QLatin1Char('+'))) {
            const QStringList parts = trimmed.split(QLatin1Char('+'));
            for (int i = 0; i < parts.size(); ++i) {
                const QString p = parts[i].trimmed();
                if (p.isEmpty()) {
                    continue;
                }
                if (mod_start_rx.match(p).hasMatch()) {
                    add_token(parts.mid(i).join(QStringLiteral(" + ")));
                    break;
                }
                if (!strict_official_only || lang_tag_rx.match(p).hasMatch()) {
                    add_token(p);
                }
            }
            return;
        }
        if (!strict_official_only || lang_tag_rx.match(trimmed).hasMatch()) {
            add_token(trimmed);
        }
    };

    for (const QString& raw : raw_langs) {
        const QString entry = raw.trimmed();
        if (entry.isEmpty()) {
            continue;
        }
        if (entry.contains(QLatin1Char('[')) && entry.contains(QLatin1Char(']'))) {
            qsizetype last_pos = 0;
            auto it = bracket_rx.globalMatch(entry);
            while (it.hasNext()) {
                const auto m = it.next();
                const QString outside = entry.mid(last_pos, m.capturedStart() - last_pos);
                for (const QString& piece : outside.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
                    add_structured_segment(piece, false);
                }
                add_structured_segment(m.captured(1), false);
                last_pos = m.capturedEnd();
            }
            const QString tail = entry.mid(last_pos);
            for (const QString& piece : tail.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
                add_structured_segment(piece, false);
            }
        } else if (entry.contains(QLatin1Char(',')) && !mod_start_rx.match(entry).hasMatch()) {
            for (const QString& piece : entry.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
                add_structured_segment(piece, false);
            }
        } else {
            add_structured_segment(entry, false);
        }
    }

    for (const QString* src : {&final_title, &title, &file_name}) {
        if (src->isEmpty()) {
            continue;
        }
        auto it = bracket_rx.globalMatch(*src);
        while (it.hasNext()) {
            add_structured_segment(it.next().captured(1), true);
        }
    }

    QStringList out;
    if (has_official_rus) {
        out.append(QStringLiteral("RUS"));
        out.append(QStringLiteral("ENG"));
        for (const QString& l : official_langs) {
            if (l.compare(QStringLiteral("RUS"), Qt::CaseInsensitive) != 0 &&
                l.compare(QStringLiteral("ENG"), Qt::CaseInsensitive) != 0) {
                out.append(l);
            }
        }
    } else {
        out = official_langs;
    }
    for (const QString& m : mod_langs) {
        if (!out.contains(m, Qt::CaseInsensitive)) {
            out.append(m);
        }
    }
    return out;
}

inline bool MatchesRusFilter(const QStringList& text_langs, const QString& title,
                             const QString& final_title) {
    static const QRegularExpression lang_ru_rx(
        QStringLiteral(R"(\b(?:ru|rus|russian)\b)"), QRegularExpression::CaseInsensitiveOption);
    for (const QString& l : text_langs) {
        if (lang_ru_rx.match(l).hasMatch() || l.contains(QStringLiteral("рус"), Qt::CaseInsensitive)) {
            return true;
        }
    }
    static const QRegularExpression title_ru_rx(
        QStringLiteral(R"(\[\s*ru(?:s)?\s*\]|\(\s*ru(?:s)?\s*\)|\bmod\s*-\s*(?:m\.\s*)?ru(?:s)?\b|рус|русификатор|озвучка)"),
        QRegularExpression::CaseInsensitiveOption);
    return title_ru_rx.match(title).hasMatch() || title_ru_rx.match(final_title).hasMatch();
}

inline bool MatchesModFilter(const QStringList& text_langs, const QString& title,
                             const QString& final_title, int mod_count = 0) {
    if (mod_count > 0) {
        return true;
    }
    static const QRegularExpression mod_rx(
        QStringLiteral(R"(\bmod\b|русификатор|озвучка)"), QRegularExpression::CaseInsensitiveOption);
    for (const QString& l : text_langs) {
        if (mod_rx.match(l).hasMatch()) {
            return true;
        }
    }
    return mod_rx.match(title).hasMatch() || mod_rx.match(final_title).hasMatch();
}

inline bool MatchesLanguageSearch(const QStringList& text_langs, const QString& query) {
    QString q = NormalizeUnicodeDashesAscii(query).trimmed().toLower();
    if (q.isEmpty()) {
        return false;
    }
    while (q.startsWith(QLatin1Char('[')) && q.endsWith(QLatin1Char(']')) && q.size() >= 2) {
        q = q.mid(1, q.size() - 2).trimmed();
    }
    if (q == QStringLiteral("ru")) {
        q = QStringLiteral("rus");
    } else if (q == QStringLiteral("en")) {
        q = QStringLiteral("eng");
    }
    for (const QString& l : text_langs) {
        const QString ll = NormalizeUnicodeDashesAscii(l).toLower();
        if (ll.contains(q)) {
            return true;
        }
    }
    return false;
}

inline bool NormalizeCatalogJsonObject(QJsonObject& obj) {
    bool changed = false;
    const QString raw_title = obj[QStringLiteral("title")].toString();
    const QString norm_title = NormalizeRuTagInTitle(raw_title);
    if (norm_title != raw_title) {
        obj[QStringLiteral("title")] = norm_title;
        changed = true;
    }

    const QString raw_final = obj[QStringLiteral("finalTitle")].toString();
    const QString norm_final = NormalizeRuTagInTitle(raw_final);
    if (norm_final != raw_final) {
        obj[QStringLiteral("finalTitle")] = norm_final;
        changed = true;
    }

    const QString file_name = obj[QStringLiteral("fileName")].toString().trimmed();
    QStringList raw_langs;
    const QJsonArray lang_arr = obj[QStringLiteral("textLangs")].toArray();
    raw_langs.reserve(lang_arr.size());
    for (const auto& lv : lang_arr) {
        raw_langs.append(lv.toString());
    }
    const QStringList norm_langs = NormalizeTextLangs(raw_langs, norm_title, norm_final, file_name);
    if (norm_langs != raw_langs) {
        QJsonArray out_arr;
        for (const QString& l : norm_langs) {
            out_arr.append(l);
        }
        obj[QStringLiteral("textLangs")] = out_arr;
        changed = true;
    }
    return changed;
}

inline bool NormalizeCatalogJsonArray(QJsonArray& arr) {
    bool changed = false;
    for (int i = 0; i < arr.size(); ++i) {
        if (!arr[i].isObject()) {
            continue;
        }
        QJsonObject obj = arr[i].toObject();
        if (NormalizeCatalogJsonObject(obj)) {
            arr[i] = obj;
            changed = true;
        }
    }
    return changed;
}

inline QString NormalizeCloudFileNameStem(const QString& file_name) {
    QString s = file_name.trimmed();
    if (s.isEmpty()) {
        return {};
    }
    const int slash = (std::max)(s.lastIndexOf(QLatin1Char('/')), s.lastIndexOf(QLatin1Char('\\')));
    if (slash >= 0) {
        s = s.mid(slash + 1).trimmed();
    }
    static const QRegularExpression ext_rx(
        QStringLiteral(R"(\.(nsz|nsp|xci|xcz)$)"), QRegularExpression::CaseInsensitiveOption);
    s.remove(ext_rx);
    s.replace(QLatin1Char(':'), QLatin1Char('-'));
    s.replace(QLatin1Char('/'), QLatin1Char('-'));
    s.replace(QLatin1Char('\\'), QLatin1Char('-'));
    s = NormalizeUnicodeDashesAscii(s);
    s = NormalizeRuTagInTitle(s);
    static const QRegularExpression dash_rx(QStringLiteral(R"(\s*-\s*)"));
    s.replace(dash_rx, QStringLiteral(" - "));
    static const QRegularExpression ws_rx(QStringLiteral(R"(\s+)"));
    s.replace(ws_rx, QStringLiteral(" "));
    return s.trimmed().toLower();
}

inline QString CleanVersionToken(QString ver) {
    ver = ver.trimmed();
    if (ver.startsWith(QLatin1Char('v'), Qt::CaseInsensitive)) {
        ver.remove(0, 1);
        ver = ver.trimmed();
    }
    const int sp = ver.indexOf(QLatin1Char(' '));
    if (sp > 0) {
        ver = ver.left(sp).trimmed();
    }
    return ver;
}

inline QString ExtractInternalBuildNumber(const QString& code_name, const QString& file_name,
                                          const QString& final_title, const QString& title,
                                          const QString& version_str) {
    const QString cn = code_name.trimmed();
    if (!cn.isEmpty()) {
        static const QRegularExpression digits_rx(QStringLiteral(R"(^\d{1,10}$)"));
        if (digits_rx.match(cn).hasMatch()) {
            bool ok = false;
            const quint64 val = cn.toULongLong(&ok);
            if (ok) {
                return QString::number(val);
            }
        }
    }

    static const QRegularExpression full_rx(
        QStringLiteral(R"(\(\s*[^-\)]+?\s*-\s*(\d{5,8})\s*-\s*[0-9A-Fa-f]{16}\s*\))"));
    for (const QString* src : {&file_name, &final_title, &title}) {
        if (!src->isEmpty()) {
            const auto m = full_rx.match(*src);
            if (m.hasMatch()) {
                return m.captured(1);
            }
        }
    }

    static const QRegularExpression loose_rx(
        QStringLiteral(R"((?:^|[\s\[\(vV])(\d{5,8})(?:$|[\s\]\)]))"));
    for (const QString* src : {&file_name, &final_title, &title}) {
        if (!src->isEmpty()) {
            auto it = loose_rx.globalMatch(*src);
            while (it.hasNext()) {
                const auto m = it.next();
                const QString num = m.captured(1);
                if (num.length() >= 5 && num.length() <= 8) {
                    return num;
                }
            }
        }
    }

    // Fixed Switch semantic build math: minor step is 65536 (never 655360).
    const QString clean_v = CleanVersionToken(version_str);
    const QStringList parts = clean_v.split(QLatin1Char('.'));
    if (parts.size() >= 3) {
        bool ok1 = false, ok2 = false, ok3 = false;
        const int major = parts[0].toInt(&ok1);
        const int minor = parts[1].toInt(&ok2);
        const int patch = parts[2].toInt(&ok3);
        if (ok1 && ok2 && ok3) {
            const quint64 internal_ver =
                (static_cast<quint64>((std::max)(0, major - 1)) * 655360ULL) +
                (static_cast<quint64>((std::max)(0, minor)) * 65536ULL) +
                (static_cast<quint64>((std::max)(0, patch)) * 65536ULL);
            return QString::number(internal_ver);
        }
    } else if (parts.size() == 2) {
        bool ok1 = false, ok2 = false;
        const int major = parts[0].toInt(&ok1);
        const int minor = parts[1].toInt(&ok2);
        if (ok1 && ok2) {
            const quint64 internal_ver =
                (static_cast<quint64>((std::max)(0, major - 1)) * 655360ULL) +
                (static_cast<quint64>((std::max)(0, minor)) * 65536ULL);
            return QString::number(internal_ver);
        }
    }
    return QStringLiteral("0");
}

inline QJsonArray DeduplicateServerVariantsByFormat(const QJsonArray& server_variants,
                                                    const QString& primary_file_name) {
    const QString primary_stem = NormalizeCloudFileNameStem(primary_file_name);
    QMap<QString, QJsonObject> best_by_fmt;
    QStringList fmt_order;

    for (const auto& sv_val : server_variants) {
        if (!sv_val.isObject()) {
            continue;
        }
        const QJsonObject sv = sv_val.toObject();
        const QString v_fmt =
            sv[QStringLiteral("format")].toString().trimmed().remove(QLatin1Char('.')).toLower();
        if (v_fmt.isEmpty()) {
            continue;
        }
        if (!best_by_fmt.contains(v_fmt)) {
            best_by_fmt.insert(v_fmt, sv);
            fmt_order.append(v_fmt);
            continue;
        }
        const QJsonObject& cur = best_by_fmt[v_fmt];
        const QString cur_stem = NormalizeCloudFileNameStem(cur[QStringLiteral("fileName")].toString());
        const QString new_stem = NormalizeCloudFileNameStem(sv[QStringLiteral("fileName")].toString());
        const bool cur_primary = !primary_stem.isEmpty() && cur_stem == primary_stem;
        const bool new_primary = !primary_stem.isEmpty() && new_stem == primary_stem;
        const qint64 cur_bytes = cur[QStringLiteral("sizeBytes")].toVariant().toLongLong();
        const qint64 new_bytes = sv[QStringLiteral("sizeBytes")].toVariant().toLongLong();
        if ((new_primary && !cur_primary) || (new_primary == cur_primary && new_bytes > cur_bytes)) {
            best_by_fmt[v_fmt] = sv;
        }
    }

    QJsonArray out;
    for (const QString& fmt : fmt_order) {
        out.append(best_by_fmt.value(fmt));
    }
    return out;
}

inline QString BuildCatalogDedupKey(const QString& serial_id, const QString& version,
                                    const QString& internal_version, const QStringList& regions,
                                    const QStringList& text_langs, int mod_count, int dlc_count,
                                    const QString& real_extension, const QString& file_name,
                                    const QString& sha256) {
    QString ext = real_extension.trimmed().toLower();
    if (ext.startsWith(QLatin1Char('.'))) {
        ext.remove(0, 1);
    }
    const QString clean_sha = sha256.trimmed().toLower();
    if (!clean_sha.isEmpty()) {
        return QStringLiteral("sha:%1|%2").arg(clean_sha, ext);
    }
    const QString stem = NormalizeCloudFileNameStem(file_name);
    if (!stem.isEmpty()) {
        return QStringLiteral("file:%1|%2").arg(stem, ext);
    }
    QStringList reg_sorted;
    for (const QString& r : regions) {
        reg_sorted.append(r.trimmed().toUpper());
    }
    reg_sorted.sort();
    QStringList lang_sorted;
    for (const QString& l : NormalizeTextLangs(text_langs)) {
        lang_sorted.append(l.trimmed().toUpper());
    }
    lang_sorted.sort();
    return QStringLiteral("meta:%1|%2|%3|%4|%5|%6|%7|%8")
        .arg(serial_id.trimmed().toUpper(), CleanVersionToken(version), internal_version.trimmed(),
             reg_sorted.join(QLatin1Char(',')), lang_sorted.join(QLatin1Char(',')),
             QString::number(mod_count), QString::number(dlc_count), ext);
}

inline bool ReconcileDisplayTitleWithFileName(const QString& file_name, QString& final_title,
                                              const QString& obj_version, QString& out_version,
                                              QString& out_internal_ver, QString& out_serial_id) {
    static const QRegularExpression ver_rx(
        QStringLiteral(R"(\(\s*([^-\)]+?)\s*-\s*(\d+)\s*-\s*([0-9A-Fa-f]{16})\s*\))"));
    QString file_stem = file_name.trimmed();
    static const QRegularExpression ext_rx(
        QStringLiteral(R"(\.(nsz|nsp|xci|xcz)$)"), QRegularExpression::CaseInsensitiveOption);
    file_stem.remove(ext_rx);

    auto m = ver_rx.match(file_stem);
    bool from_file = m.hasMatch();
    if (!m.hasMatch()) {
        m = ver_rx.match(final_title);
    }
    if (m.hasMatch()) {
        const QString v_str = CleanVersionToken(m.captured(1));
        if (!v_str.isEmpty()) {
            out_version = v_str;
        }
        out_internal_ver = m.captured(2).trimmed();
        if (out_serial_id.trimmed().isEmpty()) {
            out_serial_id = m.captured(3).trimmed();
        }
        if (from_file) {
            const auto m_ft = ver_rx.match(final_title);
            if (!m_ft.hasMatch() || CleanVersionToken(m_ft.captured(1)) != v_str) {
                final_title = NormalizeRuTagInTitle(file_stem);
                return true;
            }
        }
    }
    final_title = NormalizeRuTagInTitle(final_title);
    const QString clean_obj_v = CleanVersionToken(obj_version);
    if (!clean_obj_v.isEmpty() && out_version.trimmed().isEmpty()) {
        out_version = clean_obj_v;
    }
    return false;
}

} // namespace StormSgw
