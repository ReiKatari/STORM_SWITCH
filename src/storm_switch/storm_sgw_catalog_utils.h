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
    s.replace(QChar(0x2013), QLatin1Char('-'));
    s.replace(QChar(0x2014), QLatin1Char('-'));
    s.replace(QChar(0xA789), QLatin1Char('-'));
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
    for (const QString& l : text_langs) {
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
                final_title = file_stem;
                return true;
            }
        }
    }
    const QString clean_obj_v = CleanVersionToken(obj_version);
    if (!clean_obj_v.isEmpty() && out_version.trimmed().isEmpty()) {
        out_version = clean_obj_v;
    }
    return false;
}

} // namespace StormSgw
