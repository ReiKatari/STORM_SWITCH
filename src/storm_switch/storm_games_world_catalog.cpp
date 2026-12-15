// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "storm_switch/storm_games_world_internal.h"

void StormGamesWorldDialog::OnManualRefreshCatalog() {
    manual_refresh_requested = true;
    probe_bypass_cache = true;
    AbortMissingGameProbes();
    {
        std::lock_guard<std::mutex> lock(s_global_cache_mutex);
        s_cached_catalog_games = QJsonArray();
    }
    cloud_formats_map.clear();
    StormCatalogCache::Instance().ClearCache();
    OnFetchCatalog();
}

void StormGamesWorldDialog::OnFetchCatalog() {
    status_label->setText(tr("Загрузка каталога с stormgamesworld.ru..."));
    refresh_btn->setEnabled(false);
    AbortMissingGameProbes();

    if (formats_reply) {
        disconnect(formats_reply, nullptr, nullptr, nullptr);
        formats_reply->abort();
        formats_reply->deleteLater();
        formats_reply = nullptr;
    }
    const qint64 ts = QDateTime::currentMSecsSinceEpoch();
    QNetworkRequest fmt_req(QUrl(QStringLiteral("https://stormgamesworld.ru/uploads/switch-catalog-formats.json?t=%1").arg(ts)));
    fmt_req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("STORM_SWITCH/18.9.4 (Windows x64)"));
    fmt_req.setRawHeader("Cache-Control", "no-cache");
    formats_reply = network_mgr->get(fmt_req);
    connect(formats_reply, &QNetworkReply::finished, this, &StormGamesWorldDialog::OnFormatsReplyFinished);
}

void StormGamesWorldDialog::OnFormatsReplyFinished() {
    if (is_closing) return;
    if (formats_reply) {
        if (formats_reply->error() == QNetworkReply::NoError) {
            const QJsonDocument fmt_doc = QJsonDocument::fromJson(formats_reply->readAll());
            if (fmt_doc.isObject()) {
                cloud_formats_map.clear();
                const QJsonObject root_obj = fmt_doc.object();
                for (auto it = root_obj.begin(); it != root_obj.end(); ++it) {
                    bool ok_id = false;
                    const int gid = it.key().toInt(&ok_id);
                    if (ok_id && it.value().isArray()) {
                        cloud_formats_map.insert(gid, it.value().toArray());
                    }
                }
            }
        }
        formats_reply->deleteLater();
        formats_reply = nullptr;
    }

    const qint64 ts = QDateTime::currentMSecsSinceEpoch();
    QNetworkRequest req(QUrl(QStringLiteral("https://stormgamesworld.ru/api/games/index?refresh=1&t=%1").arg(ts)));
    req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("STORM_SWITCH/18.9.4 (Windows x64)"));
    req.setRawHeader("Cache-Control", "no-cache");

    if (catalog_reply) {
        catalog_reply->abort();
        catalog_reply->deleteLater();
    }
    catalog_reply = network_mgr->get(req);
    connect(catalog_reply, &QNetworkReply::finished, this, &StormGamesWorldDialog::OnCatalogReplyFinished);
}

QString StormGamesWorldDialog::GetProbeCacheFilePath() const {
    const auto cache_dir = Common::FS::GetEdenPath(Common::FS::EdenPath::CacheDir);
    const QString cache_dir_q = QString::fromStdString(Common::FS::PathToUTF8String(cache_dir));
    return QDir(cache_dir_q).filePath(QStringLiteral("storm_games_world_probe_cache.json"));
}

void StormGamesWorldDialog::LoadProbeCache() {
    if (probe_cache_loaded) return;
    probe_cache_loaded = true;
    QFile f(GetProbeCacheFilePath());
    if (!f.exists() || !f.open(QIODevice::ReadOnly)) return;
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    if (doc.isObject()) {
        probe_cache_obj = doc.object();
    }
}

void StormGamesWorldDialog::SaveProbeCache() const {
    const QString path = GetProbeCacheFilePath();
    QFileInfo fi(path);
    QDir().mkpath(fi.absolutePath());
    QFile f(path);
    if (f.open(QIODevice::WriteOnly)) {
        f.write(QJsonDocument(probe_cache_obj).toJson(QJsonDocument::Compact));
        f.close();
    }
}

static void ApplyProbedVariantToObj(QJsonObject& obj, const QString& fmt_in,
                                    const QString& file_name, qint64 size_bytes) {
    const QString fmt = fmt_in.isEmpty() ? QStringLiteral("nsz") : fmt_in.toLower();
    const QString ext = QString(QLatin1Char('.') + fmt);
    const QString existing_sz = obj[QStringLiteral("size")].toString().trimmed();
    QString size_str = existing_sz;
    if (size_bytes > 0 && (size_str.isEmpty() || size_str == QStringLiteral("-"))) {
        if (size_bytes >= 1024LL * 1024LL * 1024LL) {
            size_str = QString::number(static_cast<double>(size_bytes) / (1024.0 * 1024.0 * 1024.0), 'f', 2)
                           .replace(QLatin1Char('.'), QLatin1Char(',')) + QStringLiteral(" ГБ");
        } else if (size_bytes >= 1024LL * 1024LL) {
            size_str = QString::number(static_cast<double>(size_bytes) / (1024.0 * 1024.0), 'f', 2)
                           .replace(QLatin1Char('.'), QLatin1Char(',')) + QStringLiteral(" МБ");
        } else {
            const qint64 kb = (size_bytes / 1024 > 1) ? (size_bytes / 1024) : 1;
            size_str = QString::number(kb) + QStringLiteral(" КБ");
        }
    }
    QJsonObject v_obj;
    v_obj[QStringLiteral("format")] = fmt;
    v_obj[QStringLiteral("extension")] = ext;
    if (!file_name.isEmpty()) v_obj[QStringLiteral("fileName")] = file_name;
    if (size_bytes > 0) v_obj[QStringLiteral("sizeBytes")] = size_bytes;
    if (!size_str.isEmpty()) v_obj[QStringLiteral("size")] = size_str;
    QJsonArray v_arr;
    v_arr.append(v_obj);
    obj[QStringLiteral("variants")] = v_arr;
    obj[QStringLiteral("format")] = fmt;
    obj[QStringLiteral("extension")] = ext;
    if (!file_name.isEmpty()) obj[QStringLiteral("fileName")] = file_name;
    if (size_bytes > 0) obj[QStringLiteral("fileSizeBytes")] = size_bytes;
    if (!size_str.isEmpty()) obj[QStringLiteral("size")] = size_str;
    obj[QStringLiteral("fileExists")] = true;
    obj[QStringLiteral("hasFile")] = true;
}

static bool IsExcludedHomebrewCatalogId(int gid) {
    return gid == 1305 || gid == 1306 || gid == 1342 || gid == 1343 ||
           gid == 1344 || gid == 1345 || gid == 1349;
}


void StormGamesWorldDialog::OnCatalogReplyFinished() {
    if (is_closing) return;
    refresh_btn->setEnabled(true);
    if (!catalog_reply) return;

    if (catalog_reply->error() != QNetworkReply::NoError) {
        if (all_games.empty()) {
            status_label->setText(tr("Ошибка подключения: %1").arg(catalog_reply->errorString()));
        }
        catalog_reply->deleteLater();
        catalog_reply = nullptr;
        return;
    }

    const QByteArray raw_data = catalog_reply->readAll();
    catalog_reply->deleteLater();
    catalog_reply = nullptr;

    LoadProbeCache();
    const bool bypass_probe = probe_bypass_cache || manual_refresh_requested;
    probe_bypass_cache = false;
    manual_refresh_requested = false;
    const qint64 now_ms = QDateTime::currentMSecsSinceEpoch();
    constexpr qint64 PROBE_OK_TTL_MS = 24LL * 3600LL * 1000LL;
    constexpr qint64 PROBE_404_TTL_MS = 6LL * 3600LL * 1000LL;

    auto parse_bool_val = [](const QJsonValue bitand v) -> bool {
        if (v.isBool()) return v.toBool();
        if (v.isDouble()) return v.toInt() > 0;
        if (v.isString()) {
            const QString s = v.toString().trimmed().toLower();
            return s == QStringLiteral("true") or s == QStringLiteral("1") or s == QStringLiteral("yes");
        }
        return false;
    };

    // Filter incoming catalog so Nintendo Switch / Switch 2 games with real downloadable files are kept.
    // Newly added games not yet present in static switch-catalog-formats.json are verified via
    // bounded parallel HEAD /api/games/{id}/download probes instead of being silently dropped.
    QJsonArray filtered_arr;
    QVector<QJsonObject> candidates_to_probe;
    const QJsonDocument incoming_doc = QJsonDocument::fromJson(raw_data);
    if (incoming_doc.isArray()) {
        for (const auto bitand val : incoming_doc.array()) {
            if (!val.isObject()) continue;
            const QJsonObject obj = val.toObject();
            const QString platform = obj[QStringLiteral("platformName")].toString();
            const QString platform_type = obj[QStringLiteral("platformTypeName")].toString();
            const bool fe = parse_bool_val(obj[QStringLiteral("fileExists")]);
            const bool hf = parse_bool_val(obj[QStringLiteral("hasFile")]);
            const QString sz = obj[QStringLiteral("size")].toString().trimmed();
            const bool sz_ok = !sz.isEmpty() and
                               sz != QStringLiteral("-") and
                               sz != QStringLiteral("null") and
                               sz != QStringLiteral("0") and
                               sz != QStringLiteral("0 B") and
                               sz != QStringLiteral("0,00 B") and
                               sz != QStringLiteral("0.00 B") and
                               sz != QStringLiteral("0,00 MB") and
                               sz != QStringLiteral("0.00 MB") and
                               !sz.startsWith(QStringLiteral("0 B")) and
                               !sz.startsWith(QStringLiteral("0.00")) and
                               !sz.startsWith(QStringLiteral("0,00"));

            bool pos_bytes = true;
            if (obj.contains(QStringLiteral("fileSizeBytes")) and !obj[QStringLiteral("fileSizeBytes")].isNull()) {
                pos_bytes = (obj[QStringLiteral("fileSizeBytes")].toVariant().toLongLong() > 0);
            }

            const bool is_sw1 = (platform == QStringLiteral("Nintendo Switch"));
            const bool is_sw2 = (platform == QStringLiteral("Nintendo Switch 2"));
            if (!(is_sw1 || is_sw2) || platform_type != QStringLiteral("CONSOLES")) {
                continue;
            }

            QJsonObject merged_obj = obj;
            const int gid = merged_obj[QStringLiteral("id")].toInt();
            bool has_manifest_variant = false;
            if (cloud_formats_map.contains(gid)) {
                const QJsonArray v_arr = cloud_formats_map.value(gid);
                if (!v_arr.isEmpty()) {
                    if (!merged_obj.contains(QStringLiteral("variants"))) {
                        merged_obj[QStringLiteral("variants")] = v_arr;
                    }
                    const QJsonObject primary = v_arr.first().toObject();
                    const QString p_fmt = primary[QStringLiteral("format")].toString();
                    if (!p_fmt.isEmpty()) {
                        merged_obj[QStringLiteral("format")] = p_fmt;
                        merged_obj[QStringLiteral("extension")] = QString(QLatin1Char('.') + p_fmt.toLower());
                    }
                    const QString p_file = primary[QStringLiteral("fileName")].toString();
                    if (!p_file.isEmpty()) {
                        merged_obj[QStringLiteral("fileName")] = p_file;
                    }
                    const qint64 p_bytes = primary[QStringLiteral("sizeBytes")].toVariant().toLongLong();
                    if (p_bytes > 0) {
                        merged_obj[QStringLiteral("fileSizeBytes")] = p_bytes;
                        merged_obj[QStringLiteral("fileExists")] = true;
                        merged_obj[QStringLiteral("hasFile")] = true;
                        has_manifest_variant = true;
                    }
                    const QString p_size_str = primary[QStringLiteral("size")].toString().trimmed();
                    if (!p_size_str.isEmpty() && (!sz_ok)) {
                        merged_obj[QStringLiteral("size")] = p_size_str;
                    }
                }
            }

            const QJsonArray check_variants = merged_obj[QStringLiteral("variants")].toArray();
            const bool is_valid = is_sw2
                ? (has_manifest_variant || (fe && hf && sz_ok && pos_bytes))
                : (fe && hf && sz_ok && pos_bytes &&
                   (cloud_formats_map.isEmpty() || !check_variants.isEmpty() || cloud_formats_map.contains(gid)));

            if (is_valid) {
                filtered_arr.append(merged_obj);
            } else if (!is_sw2 && fe && hf && sz_ok && pos_bytes && gid > 0 &&
                       !IsExcludedHomebrewCatalogId(gid)) {
                const QString key = QString::number(gid);
                const QString cur_title = merged_obj[QStringLiteral("finalTitle")].toString();
                bool handled_by_cache = false;
                if (!bypass_probe && probe_cache_obj.contains(key)) {
                    const QJsonObject cached = probe_cache_obj[key].toObject();
                    const int st = cached[QStringLiteral("status")].toInt();
                    const qint64 ts_cached = cached[QStringLiteral("ts")].toVariant().toLongLong();
                    const bool same_meta =
                        cached[QStringLiteral("title")].toString() == cur_title &&
                        cached[QStringLiteral("size")].toString() == sz;
                    if (same_meta && st == 200 && (now_ms - ts_cached) < PROBE_OK_TTL_MS) {
                        ApplyProbedVariantToObj(
                            merged_obj,
                            cached[QStringLiteral("format")].toString(),
                            cached[QStringLiteral("fileName")].toString(),
                            cached[QStringLiteral("sizeBytes")].toVariant().toLongLong());
                        filtered_arr.append(merged_obj);
                        handled_by_cache = true;
                    } else if (same_meta && st == 404 && (now_ms - ts_cached) < PROBE_404_TTL_MS) {
                        handled_by_cache = true;
                    }
                }
                if (!handled_by_cache) {
                    candidates_to_probe.append(merged_obj);
                }
            }
        }
    }

    active_filtered_arr = filtered_arr;
    const QByteArray filtered_bytes = QJsonDocument(filtered_arr).toJson(QJsonDocument::Compact);
    ParseCatalogData(filtered_bytes);
    StormCatalogCache::Instance().SaveCache(filtered_bytes);
    int sw1_count = 0;
    int sw2_count = 0;
    for (const auto bitand g : all_games) {
        if (g.is_switch2) ++sw2_count;
        else ++sw1_count;
    }

    if (!candidates_to_probe.isEmpty()) {
        pending_probe_objects = std::move(candidates_to_probe);
        pending_probe_by_id.clear();
        for (const QJsonObject& o : pending_probe_objects) {
            pending_probe_by_id.insert(o[QStringLiteral("id")].toInt(), o);
        }
        probe_newly_verified = 0;
        probe_cache_dirty = false;
        status_label->setText(tr("Каталог загружен (%1). Проверка новых игр (%2)...")
            .arg(all_games.size()).arg(pending_probe_objects.size()));
        StartMissingGameProbes();
    } else {
        status_label->setText(tr("Каталог обновлен. Всего игр: %1 (Nintendo Switch: %2, Switch 2: %3)")
            .arg(all_games.size()).arg(sw1_count).arg(sw2_count));
    }
}

void StormGamesWorldDialog::StartMissingGameProbes() {
    ++probe_generation;
    DispatchNextMissingProbes();
}

void StormGamesWorldDialog::DispatchNextMissingProbes() {
    if (is_closing) return;
    constexpr int MAX_CONCURRENT_PROBES = 8;
    const int gen = probe_generation;
    while (active_probe_replies.size() < MAX_CONCURRENT_PROBES && !pending_probe_objects.isEmpty()) {
        const QJsonObject obj = pending_probe_objects.takeFirst();
        const int gid = obj[QStringLiteral("id")].toInt();
        QNetworkRequest req(QUrl(QStringLiteral("https://stormgamesworld.ru/api/games/%1/download").arg(gid)));
        req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("STORM_SWITCH/18.9.4 (Windows x64)"));
        req.setRawHeader("Cache-Control", "no-cache");
        req.setTransferTimeout(8000);
        QNetworkReply* reply = network_mgr->head(req);
        active_probe_replies.insert(reply);
        connect(reply, &QNetworkReply::finished, this, [this, reply, gid, gen]() {
            OnMissingProbeFinished(reply, gid, gen);
        });
    }
    if (active_probe_replies.isEmpty() && pending_probe_objects.isEmpty()) {
        FinalizeMissingGameProbes();
    }
}

void StormGamesWorldDialog::OnMissingProbeFinished(QNetworkReply* reply, int gid, int generation) {
    active_probe_replies.remove(reply);
    if (is_closing || generation != probe_generation) {
        if (reply) reply->deleteLater();
        return;
    }

    const int status_code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QJsonObject base_obj = pending_probe_by_id.take(gid);
    const QString title_meta = base_obj[QStringLiteral("finalTitle")].toString();
    const QString size_meta = base_obj[QStringLiteral("size")].toString().trimmed();
    const qint64 now_ms = QDateTime::currentMSecsSinceEpoch();

    if (status_code == 200) {
        QString file_name;
        const QString disp = QString::fromUtf8(reply->rawHeader("Content-Disposition"));
        static const QRegularExpression re_utf8(QStringLiteral(R"re(filename\*\s*=\s*UTF-8''([^;]+))re"),
                                                QRegularExpression::CaseInsensitiveOption);
        static const QRegularExpression re_plain(QStringLiteral(R"re(filename\s*=\s*"?([^";]+)"?)re"),
                                                 QRegularExpression::CaseInsensitiveOption);
        if (const auto m_utf8 = re_utf8.match(disp); m_utf8.hasMatch()) {
            file_name = QUrl::fromPercentEncoding(m_utf8.captured(1).trimmed().toUtf8());
        } else if (const auto m_plain = re_plain.match(disp); m_plain.hasMatch()) {
            file_name = m_plain.captured(1).trimmed();
        }
        QString fmt = QString::fromUtf8(reply->rawHeader("X-Format")).trimmed().remove(QLatin1Char('.')).toLower();
        if (fmt.isEmpty() && !file_name.isEmpty()) {
            const int dot = file_name.lastIndexOf(QLatin1Char('.'));
            if (dot > 0) {
                const QString ext_cand = file_name.mid(dot + 1).toLower();
                if (ext_cand == QStringLiteral("nsz") || ext_cand == QStringLiteral("nsp") ||
                    ext_cand == QStringLiteral("xci") || ext_cand == QStringLiteral("xcz")) {
                    fmt = ext_cand;
                }
            }
        }
        if (fmt.isEmpty()) fmt = QStringLiteral("nsz");

        bool ok_len = false;
        qint64 size_bytes = QString::fromUtf8(reply->rawHeader("Content-Length")).trimmed().toLongLong(&ok_len);
        if (!ok_len || size_bytes < 0) size_bytes = 0;

        QJsonObject verified_obj = base_obj;
        ApplyProbedVariantToObj(verified_obj, fmt, file_name, size_bytes);
        active_filtered_arr.append(verified_obj);
        ++probe_newly_verified;

        QJsonObject cache_entry;
        cache_entry[QStringLiteral("status")] = 200;
        cache_entry[QStringLiteral("title")] = title_meta;
        cache_entry[QStringLiteral("size")] = size_meta;
        cache_entry[QStringLiteral("format")] = fmt;
        cache_entry[QStringLiteral("fileName")] = file_name;
        cache_entry[QStringLiteral("sizeBytes")] = size_bytes;
        cache_entry[QStringLiteral("ts")] = now_ms;
        probe_cache_obj[QString::number(gid)] = cache_entry;
        probe_cache_dirty = true;
    } else if (status_code == 404 || status_code == 410) {
        QJsonObject cache_entry;
        cache_entry[QStringLiteral("status")] = 404;
        cache_entry[QStringLiteral("title")] = title_meta;
        cache_entry[QStringLiteral("size")] = size_meta;
        cache_entry[QStringLiteral("ts")] = now_ms;
        probe_cache_obj[QString::number(gid)] = cache_entry;
        probe_cache_dirty = true;
    }

    reply->deleteLater();
    DispatchNextMissingProbes();
}

void StormGamesWorldDialog::FinalizeMissingGameProbes() {
    if (is_closing) return;
    if (probe_cache_dirty) {
        SaveProbeCache();
        probe_cache_dirty = false;
    }
    if (probe_newly_verified > 0) {
        const QByteArray updated_bytes = QJsonDocument(active_filtered_arr).toJson(QJsonDocument::Compact);
        ParseCatalogData(updated_bytes);
        StormCatalogCache::Instance().SaveCache(updated_bytes);
    }
    int sw1_count = 0;
    int sw2_count = 0;
    for (const auto bitand g : all_games) {
        if (g.is_switch2) ++sw2_count;
        else ++sw1_count;
    }
    status_label->setText(tr("Каталог обновлен. Всего игр: %1 (Nintendo Switch: %2, Switch 2: %3)")
        .arg(all_games.size()).arg(sw1_count).arg(sw2_count));
}

void StormGamesWorldDialog::ParseCatalogData(const QByteArray bitand raw_data) {
    if (is_closing) return;
    const QJsonDocument doc = QJsonDocument::fromJson(raw_data);
    if (!doc.isArray()) {
        if (status_label) {
            status_label->setText(tr("Некорректный формат ответа сервера"));
        }
        return;
    }

    const QJsonArray arr = doc.array();
    {
        std::lock_guard<std::mutex> lock(s_global_cache_mutex);
        s_cached_catalog_games = arr;
    }
    ParseCatalogArray(arr);
}

void StormGamesWorldDialog::ParseCatalogArray(const QJsonArray bitand arr) {
    if (is_closing) return;
    all_games.clear();

    auto parse_bool_val = [](const QJsonValue bitand v) -> bool {
        if (v.isBool()) return v.toBool();
        if (v.isDouble()) return v.toInt() > 0;
        if (v.isString()) {
            const QString s = v.toString().trimmed().toLower();
            return s == QStringLiteral("true") or s == QStringLiteral("1") or s == QStringLiteral("yes");
        }
        return false;
    };

    for (const auto bitand val : arr) {
        if (!val.isObject()) continue;
        const QJsonObject obj = val.toObject();

        const QString platform = obj[QStringLiteral("platformName")].toString();
        const QString platform_type = obj[QStringLiteral("platformTypeName")].toString();
        const bool file_exists = parse_bool_val(obj[QStringLiteral("fileExists")]);
        const bool has_file = parse_bool_val(obj[QStringLiteral("hasFile")]);
        const QString size_str = obj[QStringLiteral("size")].toString().trimmed();

        const bool size_valid = !size_str.isEmpty() and
                                size_str != QStringLiteral("-") and
                                size_str != QStringLiteral("null") and
                                size_str != QStringLiteral("0") and
                                size_str != QStringLiteral("0 B") and
                                size_str != QStringLiteral("0,00 B") and
                                size_str != QStringLiteral("0.00 B") and
                                size_str != QStringLiteral("0,00 MB") and
                                size_str != QStringLiteral("0.00 MB") and
                                !size_str.startsWith(QStringLiteral("0 B")) and
                                !size_str.startsWith(QStringLiteral("0.00")) and
                                !size_str.startsWith(QStringLiteral("0,00"));

        bool has_positive_bytes = true;
        if (obj.contains(QStringLiteral("fileSizeBytes")) and !obj[QStringLiteral("fileSizeBytes")].isNull()) {
            has_positive_bytes = (obj[QStringLiteral("fileSizeBytes")].toVariant().toLongLong() > 0);
        }

        const bool is_sw1_plat = (platform == QStringLiteral("Nintendo Switch"));
        const bool is_sw2_plat = (platform == QStringLiteral("Nintendo Switch 2"));
        if ((is_sw1_plat || is_sw2_plat) and
            platform_type == QStringLiteral("CONSOLES") and
            file_exists and
            has_file and
            size_valid and
            has_positive_bytes) {

            StormWorldGame g;
            g.platform_name = platform;
            g.is_switch2 = is_sw2_plat || obj[QStringLiteral("serialId")].toString().trimmed().startsWith(QStringLiteral("0400"), Qt::CaseInsensitive);
            g.id = obj[QStringLiteral("id")].toInt();
            if (g.id == 1305 || g.id == 1306 || g.id == 1342 || g.id == 1343 ||
                g.id == 1344 || g.id == 1345 || g.id == 1349) {
                continue;
            }
            g.title = obj[QStringLiteral("title")].toString();
            g.final_title = obj[QStringLiteral("finalTitle")].toString();
            g.version = obj[QStringLiteral("version")].toString();
            g.serial_id = obj[QStringLiteral("serialId")].toString();
            g.size = LocalizeSizeString(obj[QStringLiteral("size")].toString());
            g.sha256 = ExtractSha256FromJson(obj);
            g.cover_url = obj[QStringLiteral("cover")].toString();
            g.file_exists = file_exists;
            g.has_file = has_file;

            if (obj.contains(QStringLiteral("fileSizeBytes"))) {
                const qint64 fsb = obj[QStringLiteral("fileSizeBytes")].toVariant().toLongLong();
                if (fsb > 0) g.file_size_bytes = fsb;
            }
            QString detected_ext;
            if (obj.contains(QStringLiteral("format"))) {
                detected_ext = obj[QStringLiteral("format")].toString().trimmed().remove(QLatin1Char('.')).toLower();
                if (!detected_ext.isEmpty()) g.extension_verified = true;
            } else if (obj.contains(QStringLiteral("extension"))) {
                detected_ext = obj[QStringLiteral("extension")].toString().trimmed().remove(QLatin1Char('.')).toLower();
                if (!detected_ext.isEmpty()) g.extension_verified = true;
            } else if (obj.contains(QStringLiteral("fileFormat"))) {
                detected_ext = obj[QStringLiteral("fileFormat")].toString().trimmed().remove(QLatin1Char('.')).toLower();
                if (!detected_ext.isEmpty()) g.extension_verified = true;
            } else if (obj.contains(QStringLiteral("fileName"))) {
                detected_ext = QFileInfo(obj[QStringLiteral("fileName")].toString()).suffix().trimmed().toLower();
                if (!detected_ext.isEmpty()) g.extension_verified = true;
            }
            if (detected_ext.isEmpty()) {
                const QString ft = (g.final_title + QLatin1Char(' ') + g.title).toUpper();
                if (ft.contains(QStringLiteral(".NSZ")) || ft.contains(QStringLiteral("[NSZ]")) || ft.contains(QStringLiteral(" NSZ"))) {
                    detected_ext = QStringLiteral("nsz");
                } else if (ft.contains(QStringLiteral(".XCZ")) || ft.contains(QStringLiteral("[XCZ]")) || ft.contains(QStringLiteral(" XCZ"))) {
                    detected_ext = QStringLiteral("xcz");
                } else if (ft.contains(QStringLiteral(".XCI")) || ft.contains(QStringLiteral("[XCI]")) || ft.contains(QStringLiteral(" XCI"))) {
                    detected_ext = QStringLiteral("xci");
                } else {
                    static const QRegularExpression ext_rx(QStringLiteral(R"(\b(nsp|nsz|xci|xcz)\b)"), QRegularExpression::CaseInsensitiveOption);
                    auto m_ext = ext_rx.match(g.final_title);
                    if (!m_ext.hasMatch()) m_ext = ext_rx.match(g.title);
                    if (m_ext.hasMatch()) {
                        detected_ext = m_ext.captured(1).toLower();
                    }
                }
            }
            g.real_extension = detected_ext.isEmpty() ? QStringLiteral(".nsp") : (QLatin1Char('.') + detected_ext);

            static const QRegularExpression ver_rx(QStringLiteral(R"(\(\s*([^-\)]+?)\s*-\s*(\d+)\s*-\s*([0-9A-Fa-f]{16})\s*\))"));
            auto m = ver_rx.match(g.final_title);
            if (!m.hasMatch()) {
                m = ver_rx.match(g.title);
            }
            if (m.hasMatch()) {
                QString v_str = m.captured(1).trimmed();
                if (v_str.startsWith(QLatin1Char('v'), Qt::CaseInsensitive)) {
                    v_str = v_str.mid(1).trimmed();
                }
                if (!v_str.isEmpty()) {
                    g.version = v_str;
                }
                g.internal_version = m.captured(2).trimmed();
                if (g.serial_id.isEmpty()) {
                    g.serial_id = m.captured(3).trimmed();
                }
            }

            if (g.cover_url.isEmpty() && !g.serial_id.isEmpty()) {
                const QString verified_cover = GetVerifiedCoverUrlForTid(g.serial_id.trimmed().remove(QStringLiteral("0x"), Qt::CaseInsensitive).toUpper());
                if (!verified_cover.isEmpty()) {
                    g.cover_url = verified_cover;
                }
            }

            bool ok_tid = false;
            const u64 num_tid = g.serial_id.toULongLong(&ok_tid, 16);
            g.dlc_count = ExtractDlcCountFast(g.title);
            if (g.dlc_count == 0 && !g.final_title.isEmpty()) {
                g.dlc_count = ExtractDlcCountFast(g.final_title);
            }
            if (g.dlc_count == 0 && ok_tid && num_tid != 0 && TitleDB::TitleDatabase::Instance().IsLoaded()) {
                g.dlc_count = TitleDB::TitleDatabase::Instance().GetDlcCount(num_tid);
            }

            const QJsonArray reg_arr = obj[QStringLiteral("regions")].toArray();
            for (const auto& r : reg_arr) g.regions.append(r.toString());

            const QJsonArray lang_arr = obj[QStringLiteral("textLangs")].toArray();
            for (const auto& l : lang_arr) g.text_langs.append(l.toString());

            g.mod_count = ExtractModCount(g.title, g.final_title, g.text_langs);

            const QJsonArray server_variants = obj[QStringLiteral("variants")].toArray();
            if (!server_variants.isEmpty()) {
                const qsizetype v_count = server_variants.size();
                for (const auto& sv_val : server_variants) {
                    const QJsonObject sv = sv_val.toObject();
                    QString v_fmt = sv[QStringLiteral("format")].toString().trimmed().remove(QLatin1Char('.')).toLower();
                    if (v_fmt.isEmpty()) continue;
                    StormWorldGame vg = g;
                    vg.real_extension = QLatin1Char('.') + v_fmt;
                    vg.extension_verified = true;
                    const qint64 v_bytes = sv[QStringLiteral("sizeBytes")].toVariant().toLongLong();
                    if (v_bytes > 0) {
                        vg.file_size_bytes = v_bytes;
                        vg.size = StormFormat::ReadableByteSize(static_cast<qulonglong>(v_bytes));
                    } else {
                        const QString v_sz = LocalizeSizeString(sv[QStringLiteral("size")].toString());
                        if (!v_sz.isEmpty()) vg.size = v_sz;
                    }
                    if (v_fmt == QStringLiteral("nsz") && v_count > 1) {
                        vg.id = 10000000 + g.id;
                    }
                    all_games.push_back(std::move(vg));
                }
            } else {
                const QString clean_tid = g.serial_id.trimmed().remove(QStringLiteral("0x"), Qt::CaseInsensitive).toUpper();
                const auto& known_variants = GetKnownCloudVariants();
                if (known_variants.contains(clean_tid)) {
                    const auto& variants = known_variants.value(clean_tid);
                    for (const auto& v : variants) {
                        StormWorldGame vg = g;
                        vg.real_extension = v.ext;
                        vg.extension_verified = true;
                        vg.size = v.size;
                        vg.file_size_bytes = v.file_size_bytes;
                        if (v.ext.compare(QStringLiteral(".nsz"), Qt::CaseInsensitive) == 0 && variants.size() > 1) {
                            vg.id = 10000000 + g.id;
                        }
                        all_games.push_back(std::move(vg));
                    }
                } else {
                    all_games.push_back(g);
                }
            }
        }
    }

    // Group games by key to determine recommendations
    QMap<QString, QVector<int>> game_groups;
    for (int i = 0; i < static_cast<int>(all_games.size()); ++i) {
        const auto& g = all_games[i];
        const QString key = !g.serial_id.trimmed().isEmpty() ? g.serial_id.trimmed().toUpper()
            : (g.final_title.isEmpty() ? g.title.trimmed().toLower() : g.final_title.trimmed().toLower());
        game_groups[key].push_back(i);
    }

    auto calc_priority = [](const StormWorldGame& g) -> int {
        const QString t = (g.final_title + QLatin1Char(' ') + g.title).toUpper();
        if (t.contains(QStringLiteral("MOD - RUS")) || t.contains(QStringLiteral("MOD - M. RUS")) ||
            t.contains(QStringLiteral("MOD-RUS")) || t.contains(QStringLiteral("MOD - M.RUS"))) {
            return 300;
        }
        if (t.contains(QStringLiteral("[RUS]")) || t.contains(QStringLiteral("(RUS)")) ||
            t.contains(QStringLiteral(" RUS ")) || t.endsWith(QStringLiteral(" RUS"))) {
            return 200;
        }
        for (const auto& l : g.text_langs) {
            const QString lu = l.toUpper();
            if (lu == QStringLiteral("RUS") || lu.contains(QStringLiteral("RUSSIAN")) || lu.contains(QStringLiteral("РУССКИЙ"))) {
                return 200;
            }
        }
        return 100;
    };

    for (auto it = game_groups.begin(); it != game_groups.end(); ++it) {
        const auto& indices = it.value();
        // If only 1 version exists: do NOT display Recommended badge
        if (indices.size() <= 1) {
            for (int idx : indices) {
                all_games[idx].is_recommended = false;
            }
            continue;
        }

        int best_idx = -1;
        int best_priority = -1;
        QString best_version;
        int best_id = -1;

        for (int idx : indices) {
            all_games[idx].is_recommended = false;
            const auto& g = all_games[idx];
            const int prio = calc_priority(g);

            bool is_better = false;
            if (best_idx == -1) {
                is_better = true;
            } else if (prio > best_priority) {
                is_better = true;
            } else if (prio == best_priority) {
                const int cmp = StormCatalogCache::CompareVersions(g.version, best_version);
                if (cmp > 0) {
                    is_better = true;
                } else if (cmp == 0 && g.id > best_id) {
                    is_better = true;
                }
            }

            if (is_better) {
                best_idx = idx;
                best_priority = prio;
                best_version = g.version;
                best_id = g.id;
            }
        }

        if (best_idx >= 0) {
            all_games[best_idx].is_recommended = true;
        }
    }

    // Sort all_games so recommended version appears at the top within its group, followed by higher versions
    std::stable_sort(all_games.begin(), all_games.end(), [&calc_priority](const StormWorldGame& a, const StormWorldGame& b) {
        const QString key_a = !a.serial_id.trimmed().isEmpty() ? a.serial_id.trimmed().toUpper() : (a.final_title.isEmpty() ? a.title.trimmed().toLower() : a.final_title.trimmed().toLower());
        const QString key_b = !b.serial_id.trimmed().isEmpty() ? b.serial_id.trimmed().toUpper() : (b.final_title.isEmpty() ? b.title.trimmed().toLower() : b.final_title.trimmed().toLower());
        if (key_a == key_b) {
            if (a.is_recommended != b.is_recommended) {
                return a.is_recommended;
            }
            const int prio_a = calc_priority(a);
            const int prio_b = calc_priority(b);
            if (prio_a != prio_b) {
                return prio_a > prio_b;
            }
            return StormCatalogCache::CompareVersions(a.version, b.version) > 0;
        }
        return false;
    });

    PopulateGameList(search_edit ? search_edit->text() : QString());
}

void StormGamesWorldDialog::PopulateGameList(const QString bitand filter) {
    const auto& pal = StormTheme::GetThemePalette();
    int prev_selected_game_id = -1;
    if (selected_game_index >= 0 && selected_game_index < static_cast<int>(filtered_games.size())) {
        prev_selected_game_id = filtered_games[selected_game_index].id;
    } else if ((is_downloading || is_paused) && current_download_game_id != -1) {
        prev_selected_game_id = current_download_game_id;
    }
    games_tree->setUpdatesEnabled(false);
    games_tree->clear();
    filtered_games.clear();

    QString lower_filter = filter.trimmed().toLower();
    if (lower_filter.isEmpty() and search_edit) {
        lower_filter = search_edit->text().trimmed().toLower();
    }
    const QString current_dir = download_dir_edit ? download_dir_edit->text().trimmed() : GetDefaultDownloadDir();

    MergeLocalGamesIntoCatalog(current_dir);

    UpdatePlatformTabs();
    UpdateFilterPillsState();
    UpdateQueueStatusLabel();
    const QString eden_cache_path = QString::fromStdString(Common::FS::PathToUTF8String(Common::FS::GetEdenPath(Common::FS::EdenPath::CacheDir)));
    const QString gl_dir = QDir(eden_cache_path).filePath(QStringLiteral("game_list"));

    QMap<QString, int> group_counts;
    int valid_catalog_total = 0;
    for (const auto bitand g : all_games) {
        if (g.id >= 0 and (!g.file_exists or !g.has_file or g.size.trimmed().isEmpty() or g.size.trimmed() == QStringLiteral("-"))) {
            continue;
        }
        ++valid_catalog_total;
        const QString tid = g.serial_id.trimmed().toLower();
        const QString clean_title = SanitizeFileName(g.title).toLower();
        const QString key = (!tid.isEmpty() and tid != QStringLiteral("-")) ? tid : clean_title;
        group_counts[key]++;
    }

    for (const auto bitand g : all_games) {
        if (g.id >= 0 and (!g.file_exists or !g.has_file or g.size.trimmed().isEmpty() or g.size.trimmed() == QStringLiteral("-"))) {
            continue;
        }

        if (active_platform_filter == PlatformFilter::Switch1 && g.is_switch2) continue;
        if (active_platform_filter == PlatformFilter::Switch2 && !g.is_switch2) continue;

        if (filter_installed_only && !IsGameDownloaded(g, current_dir, group_counts)) continue;
        if (filter_dlc_only && g.dlc_count <= 0) continue;
        if (filter_mod_only && g.mod_count <= 0) continue;
        if (filter_rus_only) {
            const bool has_ru = g.text_langs.contains(QStringLiteral("RU"), Qt::CaseInsensitive) ||
                                g.text_langs.contains(QStringLiteral("RUS"), Qt::CaseInsensitive) ||
                                g.title.contains(QStringLiteral("рус"), Qt::CaseInsensitive) ||
                                g.final_title.contains(QStringLiteral("рус"), Qt::CaseInsensitive);
            if (!has_ru) continue;
        }
        if (!filter_format.isEmpty()) {
            const QString ext_clean = g.real_extension.trimmed().remove(QLatin1Char('.')).toLower();
            if (ext_clean != filter_format) continue;
        }

        if (!lower_filter.isEmpty()) {
            const bool match_title = g.title.toLower().contains(lower_filter);
            const bool match_final = g.final_title.toLower().contains(lower_filter);
            const bool match_tid = g.serial_id.toLower().contains(lower_filter);
            const bool match_plat = g.platform_name.toLower().contains(lower_filter);
            QString ext_clean = g.real_extension;
            ext_clean.remove(QLatin1Char('.'));
            ext_clean = ext_clean.toLower();
            const bool match_ext = ext_clean.contains(lower_filter) || g.real_extension.toLower().contains(lower_filter);
            if (!match_title and !match_final and !match_tid and !match_ext and !match_plat) {
                continue;
            }
        }

        filtered_games.push_back(g);
    }

    auto effective_bytes = [](const StormWorldGame& g) -> qint64 {
        if (g.file_size_bytes > 0) return g.file_size_bytes;
        const QString s = g.size.trimmed().toUpper();
        QString num_str;
        for (const QChar ch : s) {
            if (ch.isDigit()) num_str.append(ch);
            else if (ch == QLatin1Char('.') || ch == QLatin1Char(',')) num_str.append(QLatin1Char('.'));
        }
        const double val = num_str.toDouble();
        if (s.contains(QStringLiteral("GB")) || s.contains(QStringLiteral("ГБ"))) return static_cast<qint64>(val * 1024.0 * 1024.0 * 1024.0);
        if (s.contains(QStringLiteral("MB")) || s.contains(QStringLiteral("МБ"))) return static_cast<qint64>(val * 1024.0 * 1024.0);
        if (s.contains(QStringLiteral("KB")) || s.contains(QStringLiteral("КБ"))) return static_cast<qint64>(val * 1024.0);
        return static_cast<qint64>(val);
    };

    std::stable_sort(filtered_games.begin(), filtered_games.end(), [&](const StormWorldGame& a, const StormWorldGame& b) {
        const QString ta = (a.final_title.isEmpty() ? a.title : a.final_title);
        const QString tb = (b.final_title.isEmpty() ? b.title : b.final_title);
        switch (active_sort_mode) {
            case SortMode::TitleAsc:
                return QString::compare(ta, tb, Qt::CaseInsensitive) < 0;
            case SortMode::TitleDesc:
                return QString::compare(ta, tb, Qt::CaseInsensitive) > 0;
            case SortMode::Switch2First:
                if (a.is_switch2 != b.is_switch2) return a.is_switch2 > b.is_switch2;
                return QString::compare(ta, tb, Qt::CaseInsensitive) < 0;
            case SortMode::SizeAsc:
                return effective_bytes(a) < effective_bytes(b);
            case SortMode::SizeDesc:
                return effective_bytes(a) > effective_bytes(b);
            case SortMode::InstalledFirst: {
                const bool ia = IsGameDownloaded(a, current_dir, group_counts);
                const bool ib = IsGameDownloaded(b, current_dir, group_counts);
                if (ia != ib) return ia > ib;
                return QString::compare(ta, tb, Qt::CaseInsensitive) < 0;
            }
        }
        return false;
    });

    if (filtered_count_label) {
        filtered_count_label->setText(tr("Показано: %1 / %2").arg(filtered_games.size()).arg(valid_catalog_total));
    }

    QList<QTreeWidgetItem*> items_to_add;
    items_to_add.reserve(static_cast<int>(filtered_games.size()));

    for (size_t idx = 0; idx < filtered_games.size(); ++idx) {
        const auto bitand g = filtered_games[idx];
        const QString disp_title = g.final_title.isEmpty() ? g.title : g.final_title;
        const QString langs = g.text_langs.isEmpty() ? tr("Multi") : g.text_langs.join(QStringLiteral(", "));

        auto* item = new QTreeWidgetItem();
        item->setText(0, disp_title);
        item->setForeground(0, QBrush(QColor(pal.textPrimary)));
        item->setSizeHint(0, QSize(0, 34));

        const QString item_tid = g.serial_id.trimmed().remove(QStringLiteral("0x"), Qt::CaseInsensitive).toUpper();
        if (!item_tid.isEmpty() and item_tid != QStringLiteral("-")) {
            const QString icon_file = QDir(gl_dir).filePath(item_tid + QStringLiteral(".jpeg"));
            if (QFile::exists(icon_file)) {
                item->setIcon(0, QIcon(icon_file));
            }
        }

        // Column 1: Platform
        if (g.is_switch2) {
            item->setText(1, QStringLiteral("Switch 2"));
            item->setForeground(1, QBrush(QColor(QStringLiteral("#FF4D5E"))));
            QFont pf = item->font(1);
            pf.setBold(true);
            item->setFont(1, pf);
            item->setToolTip(1, QStringLiteral("Nintendo Switch 2"));
        } else {
            item->setText(1, QStringLiteral("Switch"));
            item->setForeground(1, QBrush(QColor(pal.accent)));
            item->setToolTip(1, QStringLiteral("Nintendo Switch"));
        }

        // Column 2: Version + Extension
        QString ext_tag = g.real_extension.isEmpty() ? QStringLiteral("NSP") : g.real_extension;
        ext_tag.remove(QLatin1Char('.'));
        ext_tag = ext_tag.toUpper();
        const QString clean_ver = StormFormat::CleanVersion(g.version);

        if (g.is_recommended) {
            item->setText(2, QStringLiteral("%1 [%2]").arg(clean_ver, ext_tag));
            item->setForeground(2, QBrush(QColor(QStringLiteral("#10B981"))));
            item->setToolTip(2, tr("Рекомендуемая новейшая версия игры (%1)").arg(ext_tag));
        } else {
            item->setText(2, QStringLiteral("%1 [%2]").arg(clean_ver, ext_tag));
            item->setForeground(2, QBrush(QColor(pal.textPrimary)));
        }

        // Column 3: Size
        const QString sz_str = (g.file_size_bytes > 0)
            ? StormFormat::ReadableByteSize(static_cast<qulonglong>(g.file_size_bytes))
            : (g.size.isEmpty() ? tr("-") : LocalizeSizeString(g.size));
        item->setText(3, sz_str);
        item->setForeground(3, QBrush(QColor(pal.textPrimary)));

        // Column 4: DLC / MOD
        auto format_dlc_label = [](int n) -> QString {
            const int mod10 = n % 10;
            const int mod100 = n % 100;
            QString ru_word = QStringLiteral("дополнений");
            if (mod10 == 1 && mod100 != 11) {
                ru_word = QStringLiteral("дополнение");
            } else if (mod10 >= 2 && mod10 <= 4 && (mod100 < 12 || mod100 > 14)) {
                ru_word = QStringLiteral("дополнения");
            }
            return StormLang(
                QStringLiteral("%1 %2").arg(n).arg(ru_word),
                QStringLiteral("%1 DLC").arg(n));
        };
        if (g.dlc_count > 0 && g.mod_count > 0) {
            item->setText(4, QStringLiteral("%1  |  +%2 MOD").arg(format_dlc_label(g.dlc_count)).arg(g.mod_count));
            item->setForeground(4, QBrush(QColor(pal.accent)));
            item->setToolTip(4, tr("Дополнений: %1, Модификаций: %2 (нажмите для списка дополнений)").arg(g.dlc_count).arg(g.mod_count));
        } else if (g.dlc_count > 0) {
            item->setText(4, format_dlc_label(g.dlc_count));
            item->setForeground(4, QBrush(QColor(pal.accent)));
            item->setToolTip(4, tr("Нажмите для просмотра списка дополнений"));
        } else if (g.mod_count > 0) {
            item->setText(4, tr("+%1 MOD").arg(g.mod_count));
            item->setForeground(4, QBrush(QColor(QStringLiteral("#C084FC"))));
            item->setToolTip(4, tr("Вшита модификация / русификатор (%1 MOD)").arg(g.mod_count));
        } else {
            item->setText(4, QStringLiteral("-"));
            item->setForeground(4, QBrush(QColor(pal.textSecondary)));
        }

        // Column 5: Languages
        item->setText(5, langs);
        item->setForeground(5, QBrush(QColor(pal.textPrimary)));

        for (int col = 1; col <= 6; ++col) {
            item->setTextAlignment(col, Qt::AlignCenter);
        }

        // Column 6: Status
        const int qpos = QueuePosition(g.id);
        if (IsGameDownloaded(g, current_dir, group_counts)) {
            item->setText(6, tr("Скачано"));
            item->setForeground(6, QBrush(QColor(QStringLiteral("#10B981"))));
        } else if (is_downloading && current_download_game_id == g.id) {
            item->setText(6, tr("Загрузка..."));
            item->setForeground(6, QBrush(QColor(QStringLiteral("#F59E0B"))));
        } else if (qpos > 0) {
            item->setText(6, tr("В очереди #%1").arg(qpos));
            item->setForeground(6, QBrush(QColor(QStringLiteral("#38BDF8"))));
        } else {
            item->setText(6, tr("Доступно"));
            item->setForeground(6, QBrush(QColor(pal.textSecondary)));
        }

        item->setData(0, Qt::UserRole, static_cast<int>(idx));
        items_to_add.append(item);
    }

    games_tree->blockSignals(true);
    games_tree->addTopLevelItems(items_to_add);
    int restore_row = 0;
    if (prev_selected_game_id != -1) {
        for (int i = 0; i < static_cast<int>(filtered_games.size()); ++i) {
            if (filtered_games[i].id == prev_selected_game_id) {
                restore_row = i;
                break;
            }
        }
    }
    if (!filtered_games.empty() && restore_row < games_tree->topLevelItemCount()) {
        games_tree->setCurrentItem(games_tree->topLevelItem(restore_row));
        selected_game_index = restore_row;
    }
    games_tree->blockSignals(false);
    games_tree->setUpdatesEnabled(true);

    if (!filtered_games.empty()) {
        OnGameSelectionChanged();
    } else {
        selected_game_index = -1;
        download_btn->setEnabled(false);
        if (copy_tid_btn) copy_tid_btn->setEnabled(false);
        if (platform_badge) platform_badge->setVisible(false);
        title_label->setText(tr("Игры не найдены"));
        tid_label->setText(tr("Title ID: -"));
        description_browser->clear();
    }
}

