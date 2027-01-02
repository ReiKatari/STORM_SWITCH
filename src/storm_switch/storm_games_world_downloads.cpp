// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "storm_switch/storm_games_world_internal.h"
#include <QScrollBar>

void StormGamesWorldDialog::OnSearchFilterChanged(const QString bitand query) {
    static QPointer<QTimer> s_search_debounce;
    static QPointer<StormGamesWorldDialog> s_owner;
    static QString s_pending_query;
    s_pending_query = query;
    if (!s_search_debounce || s_owner != this) {
        s_owner = this;
        s_search_debounce = new QTimer(this);
        s_search_debounce->setSingleShot(true);
        connect(s_search_debounce, &QTimer::timeout, this, [this] {
            if (!games_tree) {
                return;
            }
            auto* vbar = games_tree->verticalScrollBar();
            const int prev_scroll = vbar ? vbar->value() : 0;
            PopulateGameList(s_pending_query);
            if (vbar && prev_scroll > 0) {
                vbar->setValue((std::min)(prev_scroll, vbar->maximum()));
            }
        });
    }
    s_search_debounce->start(150);
}

void StormGamesWorldDialog::OnGameSelectionChanged() {
    const auto items = games_tree->selectedItems();
    if (items.isEmpty()) {
        selected_game_index = -1;
        download_btn->setEnabled(false);
        return;
    }

    const int idx = items.first()->data(0, Qt::UserRole).toInt();
    if (idx >= 0 and idx < static_cast<int>(filtered_games.size())) {
        selected_game_index = idx;
        const auto bitand game = filtered_games[idx];
        DisplayGameDetails(game);
        if (game.id < 0) {
            LoadCover(game);
            download_btn->setEnabled(false);
            download_btn->setText(tr("Уже скачано"));
            download_btn->setIcon(MakeDialogVectorIcon(DialogIcon::Check, QColor(QStringLiteral("#10B981")), 16));
            if (!is_downloading) {
                download_status_label->setText(tr("Локальная игра (уже сохранена в папке)"));
            }
        } else {
            LoadCover(game);
            if (!is_downloading) {
                FetchGameDetails(game.id);
                if (!game.extension_verified) {
                    FetchRealExtension(game.id);
                }
            }
            if (is_downloading && game.id == current_download_game_id) {
                download_btn->setEnabled(false);
                download_btn->setText(tr("Идет скачивание..."));
                download_btn->setIcon(MakeDialogVectorIcon(DialogIcon::Download, Qt::white, 16));
            } else if (is_downloading) {
                if (IsGameQueued(game.id)) {
                    download_btn->setEnabled(true);
                    download_btn->setText(tr("Убрать из очереди (#%1)").arg(QueuePosition(game.id)));
                    download_btn->setIcon(MakeDialogVectorIcon(DialogIcon::Cancel, Qt::white, 16));
                } else {
                    download_btn->setEnabled(true);
                    download_btn->setText(tr("Добавить в очередь"));
                    download_btn->setIcon(MakeDialogVectorIcon(DialogIcon::Download, Qt::white, 16));
                }
            } else {
                const QString dir_path = download_dir_edit ? download_dir_edit->text().trimmed() : QString();
                QString base_fn = SanitizeFileName(game.final_title.isEmpty() ? game.title : game.final_title);
                if (base_fn.endsWith(QStringLiteral(".nsp"), Qt::CaseInsensitive) ||
                    base_fn.endsWith(QStringLiteral(".nsz"), Qt::CaseInsensitive) ||
                    base_fn.endsWith(QStringLiteral(".xci"), Qt::CaseInsensitive) ||
                    base_fn.endsWith(QStringLiteral(".xcz"), Qt::CaseInsensitive)) {
                    base_fn.chop(4);
                }
                base_fn += (game.real_extension.isEmpty() ? QStringLiteral(".nsp") : game.real_extension);
                const QString part_p = QDir(dir_path).filePath(base_fn + QStringLiteral(".part"));
                const QFileInfo part_fi(part_p);
                if (part_fi.exists() && part_fi.size() > 0) {
                    download_btn->setText(tr("Докачать игру (%1)").arg(StormFormat::ReadableByteSize(part_fi.size())));
                    download_btn->setIcon(MakeDialogVectorIcon(DialogIcon::Play, Qt::white, 16));
                    download_status_label->setText(tr("Найден незавершенный файл (%1) - доступна докачка").arg(StormFormat::ReadableByteSize(part_fi.size())));
                    if (game.file_size_bytes > 0) {
                        progress_bar->setValue(static_cast<int>(std::min<qint64>(99, (part_fi.size() * 100) / game.file_size_bytes)));
                    }
                } else {
                    download_btn->setText(tr("Скачать игру"));
                    download_btn->setIcon(MakeDialogVectorIcon(DialogIcon::Download, Qt::white, 16));
                    progress_bar->setValue(0);
                    download_status_label->setText(tr("Готов к скачиванию"));
                }
                download_btn->setEnabled(true);
            }
        }
    }
}

void StormGamesWorldDialog::DisplayGameDetails(const StormWorldGame& game) {
    const auto pal = StormTheme::GetThemePalette();
    title_label->setText(game.final_title.isEmpty() ? game.title : game.final_title);
    const QString tid_clean = game.serial_id.trimmed();
    tid_label->setText(tr("Title ID: %1").arg(tid_clean.isEmpty() ? tr("Не указан") : tid_clean));

    const QString clean_gv = StormFormat::CleanVersion(game.version);
    const QColor acc_col(pal.accent);
    const QString acc_15 = QStringLiteral("rgba(%1, %2, %3, 0.15)").arg(acc_col.red()).arg(acc_col.green()).arg(acc_col.blue());

    if (copy_tid_btn) {
        copy_tid_btn->setEnabled(!tid_clean.isEmpty() && tid_clean != QStringLiteral("-"));
        copy_tid_btn->setText(tr("Копировать"));
    }
    if (platform_badge) {
        platform_badge->setVisible(true);
        if (game.is_switch2) {
            platform_badge->setText(QStringLiteral("Nintendo Switch 2"));
            platform_badge->setStyleSheet(QStringLiteral(
                "background: rgba(230, 0, 18, 0.22); border: 1px solid #FF3B4E; border-radius: 4px; padding: 2px 8px; color: #FF4D5E; font-size: 11px; font-weight: bold;"));
        } else {
            platform_badge->setText(QStringLiteral("Nintendo Switch"));
            platform_badge->setStyleSheet(QStringLiteral(
                "background: %1; border: 1px solid %2; border-radius: 4px; padding: 2px 8px; color: %2; font-size: 11px; font-weight: bold;").arg(acc_15, pal.accent));
        }
    }

    if (game.is_recommended) {
        version_badge->setText(tr("Версия: %1 (Рекомендуемая)").arg(clean_gv));
        version_badge->setStyleSheet(QStringLiteral("background: rgba(16, 185, 129, 0.18); border: none; border-radius: 4px; padding: 2px 8px; color: #10B981; font-size: 11px; font-weight: bold;"));
    } else {
        version_badge->setText(tr("Версия: %1").arg(clean_gv));
        version_badge->setStyleSheet(QStringLiteral("background: %1; border: none; border-radius: 4px; padding: 2px 8px; color: %2; font-size: 11px; font-weight: bold;").arg(acc_15, pal.accent));
    }
    const QString int_ver = StormSgw::ExtractInternalBuildNumber(
        game.code_name, game.file_name, game.final_title, game.title, game.version);
    internal_version_badge->setText(tr("Сборка: %1").arg(int_ver));
    internal_version_badge->setStyleSheet(QStringLiteral("background: rgba(168, 85, 247, 0.15); border: none; border-radius: 4px; padding: 2px 8px; color: #C084FC; font-size: 11px; font-weight: bold; font-family: monospace;"));

    QString ext_tag = game.real_extension.isEmpty() ? QStringLiteral("NSP") : game.real_extension;
    ext_tag.remove(QLatin1Char('.'));
    ext_tag = ext_tag.toUpper();
    if (format_badge) {
        format_badge->setText(tr("Формат: %1").arg(ext_tag));
        format_badge->setStyleSheet(QStringLiteral("background: rgba(59, 130, 246, 0.15); border: none; border-radius: 4px; padding: 2px 8px; color: #60A5FA; font-size: 11px; font-weight: bold;"));
    }

    const QString disp_size = (game.file_size_bytes > 0)
        ? StormFormat::ReadableByteSize(static_cast<qulonglong>(game.file_size_bytes))
        : (game.size.isEmpty() ? tr("Неизвестно") : LocalizeSizeString(game.size));
    size_badge->setText(tr("Размер: %1").arg(disp_size));
    size_badge->setStyleSheet(QStringLiteral("background: rgba(16, 185, 129, 0.15); border: none; border-radius: 4px; padding: 2px 8px; color: #10B981; font-size: 11px; font-weight: bold;"));

    if (game.dlc_count > 0) {
        dlc_badge->setText(tr("Дополнений: %1").arg(game.dlc_count));
        dlc_badge->setStyleSheet(QStringLiteral(
            "background: %1; border: none; "
            "border-radius: 4px; padding: 2px 8px; color: %2; font-size: 11px; font-weight: bold;").arg(acc_15, pal.accent));
        dlc_badge->setToolTip(tr("Нажмите для просмотра списка дополнений"));
    } else {
        dlc_badge->setText(tr("Дополнений: 0"));
        dlc_badge->setStyleSheet(QStringLiteral(
            "background: %1; border: none; "
            "border-radius: 4px; padding: 2px 8px; color: %2; font-size: 11px; font-weight: bold;").arg(pal.surface, pal.textSecondary));
        dlc_badge->setToolTip(QString());
    }

    if (game.mod_count > 0) {
        mod_badge->setText(tr("+%1 MOD").arg(game.mod_count));
        mod_badge->setStyleSheet(QStringLiteral("background: rgba(168, 85, 247, 0.18); border: none; border-radius: 4px; padding: 2px 8px; color: #C084FC; font-size: 11px; font-weight: bold;"));
        mod_badge->setToolTip(tr("В сборку вшиты модификации / русификатор (%1 MOD)").arg(game.mod_count));
        mod_badge->setVisible(true);
    } else {
        mod_badge->setVisible(false);
    }

    lang_badge->setText(tr("Язык: %1").arg(game.text_langs.isEmpty() ? tr("Multi") : game.text_langs.join(QStringLiteral(", "))));

    version_combo->clear();
    const QString ver_item_text = game.is_recommended
        ? tr("Основная версия (%1) [%2] - Рекомендуемая").arg(game.version.isEmpty() ? QStringLiteral("1.0.0") : game.version).arg(ext_tag)
        : tr("Основная версия (%1) [%2]").arg(game.version.isEmpty() ? QStringLiteral("1.0.0") : game.version).arg(ext_tag);
    version_combo->addItem(ver_item_text);

    // Fallback description from TitleDB if site description is not yet fetched
    if (!game.serial_id.isEmpty()) {
        bool ok = false;
        const u64 tid = game.serial_id.toULongLong(&ok, 16);
        if (ok) {
            const auto entry = TitleDB::TitleDatabase::Instance().Lookup(tid);
            if (entry && !entry->description.empty()) {
                description_browser->setHtml(QStringLiteral("<p style='line-height: 1.4; '>%1</p>")
                    .arg(QString::fromStdString(entry->description)));
                return;
            }
        }
    }

    description_browser->setHtml(tr("<p style='color: %1;'>%2<br><br><b>Платформа:</b> %3 (CONSOLES)<br><b>Идентификатор:</b> %4<br><b>Размер пакета:</b> %5</p>")
        .arg(pal.textPrimary)
        .arg(tr("Информация о пакете и файлах получена с сервера stormgamesworld.ru."))
        .arg(game.platform_name.isEmpty() ? QStringLiteral("Nintendo Switch") : game.platform_name)
        .arg(game.serial_id)
        .arg(LocalizeSizeString(game.size)));
}

bool StormGamesWorldDialog::eventFilter(QObject* watched, QEvent* event) {
    if (watched == dlc_badge && event->type() == QEvent::MouseButtonRelease) {
        ShowDlcListForCurrentGame();
        return true;
    }
    return QDialog::eventFilter(watched, event);
}

void StormGamesWorldDialog::ShowDlcListForCurrentGame() {
    if (selected_game_index < 0 || selected_game_index >= static_cast<int>(filtered_games.size())) {
        return;
    }
    const auto& game = filtered_games[selected_game_index];
    ExecStormWorldDlcListDialog(this, game);
}

void StormGamesWorldDialog::FetchGameDetails(int game_id) {
    if (is_closing) return;
    if (details_reply) {
        disconnect(details_reply, nullptr, nullptr, nullptr);
        details_reply->abort();
        details_reply->deleteLater();
        details_reply = nullptr;
    }

    const int raw_id = (game_id >= 10000000) ? (game_id - 10000000) : game_id;
    QNetworkRequest req(QUrl(QStringLiteral("https://stormgamesworld.ru/api/games?id=%1").arg(raw_id)));
    req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("STORM_SWITCH/9.5.0 (Windows x64)"));
    details_reply = network_mgr->get(req);
    connect(details_reply, &QNetworkReply::finished, this, &StormGamesWorldDialog::OnGameDetailsReplyFinished);
}

void StormGamesWorldDialog::OnGameDetailsReplyFinished() {
    if (is_closing || !details_reply) return;
    if (details_reply->error() == QNetworkReply::NoError) {
        const QByteArray raw_data = details_reply->readAll();
        const QJsonDocument doc = QJsonDocument::fromJson(raw_data);
        QJsonObject obj;
        if (doc.isObject()) {
            obj = doc.object();
        } else if (doc.isArray() && !doc.array().isEmpty()) {
            obj = doc.array().first().toObject();
        }

        if (!obj.isEmpty()) {
            const QString desc = obj[QStringLiteral("description")].toString();
            if (!desc.isEmpty()) {
                description_browser->setHtml(QStringLiteral("<p style='line-height: 1.4; '>%1</p>").arg(desc));
            }
            const qint64 bytes = obj[QStringLiteral("fileSizeBytes")].toVariant().toLongLong();
            if (bytes > 0 && selected_game_index >= 0 && selected_game_index < static_cast<int>(filtered_games.size())) {
                filtered_games[selected_game_index].file_size_bytes = bytes;
            }

            const QJsonArray dlcs_arr = obj[QStringLiteral("dlcs")].toArray();
            if (!dlcs_arr.isEmpty() && selected_game_index >= 0 && selected_game_index < static_cast<int>(filtered_games.size())) {
                filtered_games[selected_game_index].dlcs.clear();
                for (const auto& d_val : dlcs_arr) {
                    const QJsonObject d_obj = d_val.toObject();
                    StormWorldDlc dlc;
                    dlc.id = d_obj[QStringLiteral("id")].toString();
                    dlc.name = d_obj[QStringLiteral("name")].toString().trimmed();
                    dlc.description = d_obj[QStringLiteral("description")].toString().trimmed();
                    if (!dlc.name.isEmpty()) {
                        filtered_games[selected_game_index].dlcs.push_back(dlc);
                    }
                }
                if (!filtered_games[selected_game_index].dlcs.isEmpty()) {
                    filtered_games[selected_game_index].dlc_count = filtered_games[selected_game_index].dlcs.size();
                    dlc_badge->setText(tr("Дополнений: %1").arg(filtered_games[selected_game_index].dlc_count));
                }
            }

            const QJsonArray mods_arr = obj[QStringLiteral("mods")].toArray();
            if (!mods_arr.isEmpty() && selected_game_index >= 0 && selected_game_index < static_cast<int>(filtered_games.size())) {
                filtered_games[selected_game_index].mod_count = std::max(filtered_games[selected_game_index].mod_count, static_cast<int>(mods_arr.size()));
                mod_badge->setText(tr("+%1 MOD").arg(filtered_games[selected_game_index].mod_count));
                mod_badge->setToolTip(tr("В сборку вшиты модификации / русификатор (%1 MOD)").arg(filtered_games[selected_game_index].mod_count));
                mod_badge->setVisible(true);
            }
        }
    }
    if (details_reply) {
        details_reply->deleteLater();
        details_reply = nullptr;
    }
}

void StormGamesWorldDialog::FetchRealExtension(int game_id) {
    if (is_closing) return;
    if (head_reply) {
        disconnect(head_reply, nullptr, nullptr, nullptr);
        head_reply->abort();
        head_reply->deleteLater();
        head_reply = nullptr;
    }

    const int raw_id = (game_id >= 10000000) ? (game_id - 10000000) : game_id;
    QNetworkRequest req(QUrl(QStringLiteral("https://stormgamesworld.ru/api/games/%1/download").arg(raw_id)));
    req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("STORM_SWITCH/9.5.0 (Windows x64)"));
    head_reply = network_mgr->head(req);
    connect(head_reply, &QNetworkReply::finished, this, &StormGamesWorldDialog::OnHeadReplyFinished);
}

void StormGamesWorldDialog::OnHeadReplyFinished() {
    if (is_closing || !head_reply) return;

    if (head_reply->error() == QNetworkReply::NoError) {
        const QString disp = QString::fromUtf8(head_reply->rawHeader("Content-Disposition"));
        const QString x_fmt = QString::fromUtf8(head_reply->rawHeader("X-Format")).trimmed().remove(QLatin1Char('.')).toLower();
        QString real_ext;

        if (x_fmt == QLatin1String("nsz") || disp.contains(QLatin1String(".nsz"), Qt::CaseInsensitive)) {
            real_ext = QStringLiteral(".nsz");
        } else if (x_fmt == QLatin1String("xcz") || disp.contains(QLatin1String(".xcz"), Qt::CaseInsensitive)) {
            real_ext = QStringLiteral(".xcz");
        } else if (x_fmt == QLatin1String("xci") || disp.contains(QLatin1String(".xci"), Qt::CaseInsensitive)) {
            real_ext = QStringLiteral(".xci");
        } else if (x_fmt == QLatin1String("nsp") || disp.contains(QLatin1String(".nsp"), Qt::CaseInsensitive)) {
            real_ext = QStringLiteral(".nsp");
        }

        if (!real_ext.isEmpty() && selected_game_index >= 0 && selected_game_index < static_cast<int>(filtered_games.size())) {
            auto& fgame = filtered_games[selected_game_index];
            fgame.real_extension = real_ext;
            fgame.extension_verified = true;
            for (auto& ag : all_games) {
                if (ag.id == fgame.id) {
                    ag.real_extension = real_ext;
                    ag.extension_verified = true;
                    break;
                }
            }
            QString actual_tag = real_ext;
            actual_tag.remove(QLatin1Char('.'));
            actual_tag = actual_tag.toUpper();
            const QString clean_ver = StormFormat::CleanVersion(fgame.version);
            if (format_badge) {
                format_badge->setText(tr("Формат: %1").arg(actual_tag));
            }
            if (auto* cur_item = games_tree ? games_tree->currentItem() : nullptr) {
                if (cur_item->data(0, Qt::UserRole).toInt() == selected_game_index) {
                    cur_item->setText(2, QStringLiteral("%1 [%2]").arg(clean_ver, actual_tag));
                    if (fgame.is_recommended) {
                        cur_item->setToolTip(2, tr("Рекомендуемая новейшая версия игры (%1)").arg(actual_tag));
                    }
                }
            }
            version_combo->clear();
            const QString ver_item_text = fgame.is_recommended
                ? tr("Основная версия (%1) [%2] - Рекомендуемая").arg(fgame.version.isEmpty() ? QStringLiteral("1.0.0") : fgame.version).arg(actual_tag)
                : tr("Основная версия (%1) [%2]").arg(fgame.version.isEmpty() ? QStringLiteral("1.0.0") : fgame.version).arg(actual_tag);
            version_combo->addItem(ver_item_text);
        }
    }

    if (head_reply) {
        head_reply->deleteLater();
        head_reply = nullptr;
    }
}

void StormGamesWorldDialog::LoadCover(const StormWorldGame bitand game) {
    if (is_closing) return;
    if (cover_reply) {
        disconnect(cover_reply, nullptr, nullptr, nullptr);
        cover_reply->abort();
        cover_reply->deleteLater();
        cover_reply = nullptr;
    }

    // Default stylized icon placeholder
    const auto pal = StormTheme::GetThemePalette();
    QPixmap placeholder(148, 148);
    placeholder.fill(QColor(pal.surface));
    QPainter p(bitand placeholder);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QColor(pal.accent));
    p.drawRoundedRect(1, 1, 146, 146, 8, 8);
    p.setPen(QColor(pal.textPrimary));
    QFont f = p.font();
    f.setBold(true);
    f.setPointSize(9);
    p.setFont(f);
    p.drawText(QRect(6, 25, 136, 75), Qt::AlignCenter | Qt::TextWordWrap, game.final_title.isEmpty() ? game.title : game.final_title);
    p.setPen(QColor(pal.accent));
    f.setPointSize(8);
    p.setFont(f);
    p.drawText(QRect(6, 115, 136, 25), Qt::AlignCenter, game.serial_id);
    p.end();

    cover_label->setPixmap(placeholder);

    // Normalize Title ID
    QString tid = game.serial_id.trimmed().remove(QStringLiteral("0x"), Qt::CaseInsensitive).toUpper();
    if (tid.isEmpty() or tid == QStringLiteral("-")) {
        for (const auto bitand file_item : cached_dir_files) {
            if (!file_item.tid.isEmpty() and (file_item.title.compare(game.title, Qt::CaseInsensitive) == 0 or
                                              file_item.title.compare(game.final_title, Qt::CaseInsensitive) == 0 or
                                              file_item.file_name.compare(game.title, Qt::CaseInsensitive) == 0)) {
                tid = file_item.tid.trimmed().remove(QStringLiteral("0x"), Qt::CaseInsensitive).toUpper();
                break;
            }
        }
    }

    // 1. Check local emulator game_list icon cache FIRST (genuine icon extracted directly from ROM/NCA)
    const auto eden_cache = Common::FS::GetEdenPath(Common::FS::EdenPath::CacheDir);
    const QString game_list_dir = QString::fromStdString(Common::FS::PathToUTF8String(eden_cache / "game_list"));

    if (!tid.isEmpty() and tid != QStringLiteral("-")) {
        const QStringList local_icon_candidates = {
            QDir(game_list_dir).filePath(tid + QStringLiteral(".jpeg")),
            QDir(game_list_dir).filePath(tid.toLower() + QStringLiteral(".jpeg")),
            QDir(game_list_dir).filePath(tid + QStringLiteral(".jpg")),
            QDir(game_list_dir).filePath(tid + QStringLiteral(".png")),
        };
        for (const auto bitand path : local_icon_candidates) {
            if (QFile::exists(path)) {
                QFileInfo fi(path);
                if (fi.size() > 100) {
                    QPixmap local_pix;
                    if (local_pix.load(path)) {
                        cover_label->setPixmap(local_pix.scaled(148, 148, Qt::KeepAspectRatio, Qt::SmoothTransformation));
                        return;
                    }
                }
            }
        }
    }

    // 2. Cache directory: covers/switch
    const auto cache_dir = eden_cache / "covers" / "switch";
    const QString cache_dir_q = QString::fromStdString(Common::FS::PathToUTF8String(cache_dir));
    QDir().mkpath(cache_dir_q);

    current_cover_icon_key = (!tid.isEmpty() && tid != QStringLiteral("-"))
        ? tid
        : QStringLiteral("game_%1").arg(game.id);
    current_cover_cache_file = QDir(cache_dir_q).filePath(current_cover_icon_key + QStringLiteral(".jpg"));

    // Check local covers cache (supports both JPEG/PNG and legacy raw WebP bytes saved earlier)
    if (QFile::exists(current_cover_cache_file)) {
        QFileInfo fi(current_cover_cache_file);
        if (fi.size() > 500) {
            QPixmap cached_pix;
            if (cached_pix.load(current_cover_cache_file)) {
                cover_label->setPixmap(cached_pix.scaled(148, 148, Qt::KeepAspectRatio, Qt::SmoothTransformation));
                UpdateTreeIconForKey(current_cover_icon_key, cached_pix);
                return;
            }
            QFile cf(current_cover_cache_file);
            if (cf.open(QIODevice::ReadOnly)) {
                const QPixmap decoded = StormImage::DecodePixmapBytes(cf.readAll());
                cf.close();
                if (!decoded.isNull()) {
                    decoded.save(current_cover_cache_file, "JPG", 90);
                    cover_label->setPixmap(decoded.scaled(148, 148, Qt::KeepAspectRatio, Qt::SmoothTransformation));
                    UpdateTreeIconForKey(current_cover_icon_key, decoded);
                    return;
                }
            }
        }
    }

    // If local / homebrew game not in online store: do not query remote CDNs (avoid mismatched covers)
    if (game.id < 0) {
        return;
    }

    // 3. Build multi-source candidate URLs matching STORM SWITCH BOX CoverCacheService
    current_cover_candidates.clear();
    current_cover_candidate_index = 0;

    // S. Storm Switch Verified High-Res CDN Icon (Exact 1:1 match for all known games)
    if (!tid.isEmpty() and tid != QStringLiteral("-")) {
        const QString verified_url = GetVerifiedCoverUrlForTid(tid);
        if (!verified_url.isEmpty()) {
            current_cover_candidates.append(verified_url);
        }
    }

    // A. Storm Games World Cover URL (authoritative server cover, supports WebP via StormImage)
    if (!game.cover_url.isEmpty()) {
        QString full_cover;
        if (game.cover_url.startsWith(QLatin1String("http"), Qt::CaseInsensitive)) {
            full_cover = game.cover_url;
        } else {
            const qsizetype q_pos = game.cover_url.indexOf(QLatin1Char('?'));
            const QString path_part = (q_pos >= 0) ? game.cover_url.left(q_pos) : game.cover_url;
            const QString query_part = (q_pos >= 0) ? game.cover_url.mid(q_pos) : QString();
            full_cover = QStringLiteral("https://stormgamesworld.ru") +
                         QString::fromUtf8(QUrl::toPercentEncoding(path_part, "/")) + query_part;
        }
        if (!current_cover_candidates.contains(full_cover)) {
            current_cover_candidates.append(full_cover);
        }
    }

    // B. TitleDB Official Nintendo eShop Icon
    if (!tid.isEmpty() and tid != QStringLiteral("-")) {
        bool ok = false;
        const u64 tid_val = tid.toULongLong(bitand ok, 16);
        if (ok) {
            const auto entry = TitleDB::TitleDatabase::Instance().Lookup(tid_val);
            if (entry and !entry->icon_url.empty()) {
                current_cover_candidates.append(QString::fromStdString(entry->icon_url));
            }
        }
    }

    // C. LibRetro Switch Boxart CDN
    const QString raw_title = game.final_title.isEmpty() ? game.title : game.final_title;
    const QString clean_title = SanitizeLibretroName(raw_title);
    if (!clean_title.isEmpty()) {
        const QString esc_title = QString::fromUtf8(QUrl::toPercentEncoding(clean_title));
        current_cover_candidates.append(QStringLiteral("https://raw.githubusercontent.com/libretro-thumbnails/Nintendo_-_Nintendo_Switch/master/Named_Boxarts/") + esc_title + QStringLiteral(".png"));

        // Base title without parenthesis
        static const QRegularExpression reg(QStringLiteral("\\s*\\([^)]*\\)"));
        const QString base_title = clean_title.split(reg).first().trimmed();
        if (!base_title.isEmpty() and base_title != clean_title) {
            const QString esc_base = QString::fromUtf8(QUrl::toPercentEncoding(base_title));
            const QString libretro_prefix = QStringLiteral("https://raw.githubusercontent.com/libretro-thumbnails/Nintendo_-_Nintendo_Switch/master/Named_Boxarts/");
            current_cover_candidates.append(libretro_prefix + esc_base + QStringLiteral("%20(USA).png"));
            current_cover_candidates.append(libretro_prefix + esc_base + QStringLiteral("%20(World).png"));
            current_cover_candidates.append(libretro_prefix + esc_base + QStringLiteral("%20(Europe).png"));
            current_cover_candidates.append(libretro_prefix + esc_base + QStringLiteral(".png"));
        }
    }

    // D. Tinfoil and GameTDB CDNs
    if (!tid.isEmpty() and tid != QStringLiteral("-")) {
        current_cover_candidates.append(QStringLiteral("https://tinfoil.media/repo/db/icons/%1.jpg").arg(tid));
        current_cover_candidates.append(QStringLiteral("https://art.gametdb.com/switch/coverM/US/%1.jpg").arg(tid));
    }

    TryNextCoverCandidate();
}

void StormGamesWorldDialog::TryNextCoverCandidate() {
    if (is_closing) return;
    if (current_cover_candidate_index >= current_cover_candidates.size()) {
        return;
    }

    const QString url_str = current_cover_candidates[current_cover_candidate_index++];
    QNetworkRequest req{QUrl(url_str)};
    req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Mozilla/5.0 (Windows NT 10.0; Win64; x64) Chrome/122.0.0.0 Safari/537.36"));
    req.setTransferTimeout(10000);

    cover_reply = network_mgr->get(req);
    connect(cover_reply, &QNetworkReply::finished, this, [this]() {
        if (is_closing || !cover_reply) return;

        QNetworkReply* reply = cover_reply;
        cover_reply = nullptr;
        QByteArray data;
        if (reply->error() == QNetworkReply::NoError) {
            data = reply->readAll();
        }
        reply->deleteLater();

        if (data.size() > 300) {
            const QImage img = StormImage::DecodeImageBytes(data);
            if (!img.isNull()) {
                // Save decoded JPEG so future loads (including row icons) hit native Qt fast path
                img.save(current_cover_cache_file, "JPG", 90);
                const QPixmap pix = QPixmap::fromImage(img);
                if (!is_closing && cover_label) {
                    cover_label->setPixmap(pix.scaled(148, 148, Qt::KeepAspectRatio, Qt::SmoothTransformation));
                }
                UpdateTreeIconForKey(current_cover_icon_key, pix);
                return;
            }
        }

        if (!is_closing) {
            TryNextCoverCandidate();
        }
    });
}


bool StormGamesWorldDialog::IsGameQueued(int game_id) const {
    return std::find(download_queue.begin(), download_queue.end(), game_id) != download_queue.end();
}

int StormGamesWorldDialog::QueuePosition(int game_id) const {
    for (size_t i = 0; i < download_queue.size(); ++i) {
        if (download_queue[i] == game_id) return static_cast<int>(i) + 1;
    }
    return 0;
}

void StormGamesWorldDialog::RemoveFromQueue(int game_id) {
    download_queue.erase(std::remove(download_queue.begin(), download_queue.end(), game_id), download_queue.end());
    UpdateQueueStatusLabel();
}

void StormGamesWorldDialog::UpdateQueueStatusLabel() {
    if (!queue_status_label) return;
    if (download_queue.empty()) {
        queue_status_label->setVisible(false);
        queue_status_label->clear();
    } else {
        queue_status_label->setVisible(true);
        queue_status_label->setText(tr("В очереди на скачивание: %1").arg(download_queue.size()));
    }
}

void StormGamesWorldDialog::StartNextQueuedDownload() {
    while (!download_queue.empty()) {
        const int next_id = download_queue.front();
        download_queue.pop_front();
        UpdateQueueStatusLabel();
        for (const auto bitand g : all_games) {
            if (g.id == next_id) {
                StartDownloadForGame(g);
                return;
            }
        }
    }
}

void StormGamesWorldDialog::OnStartDownload() {
    if (selected_game_index < 0 or selected_game_index >= static_cast<int>(filtered_games.size())) {
        return;
    }

    const auto game = filtered_games[selected_game_index];
    if (game.id < 0) {
        return;
    }

    if (is_downloading && game.id != current_download_game_id) {
        if (IsGameQueued(game.id)) {
            RemoveFromQueue(game.id);
        } else {
            download_queue.push_back(game.id);
            UpdateQueueStatusLabel();
        }
        PopulateGameList();
        return;
    }

    StartDownloadForGame(game);
}

void StormGamesWorldDialog::StartDownloadForGame(const StormWorldGame bitand game) {

    QString dir_path = download_dir_edit->text().trimmed();
    if (IsAuxiliarySubfolder(dir_path)) {
        dir_path = GetDefaultDownloadDir();
        download_dir_edit->setText(dir_path);
    }
    QDir dir(dir_path);
    if (!dir.exists()) {
        dir.mkpath(dir_path);
    }

    QString base_filename = SanitizeFileName(game.final_title.isEmpty() ? game.title : game.final_title);
    if (base_filename.endsWith(QStringLiteral(".nsp"), Qt::CaseInsensitive) ||
        base_filename.endsWith(QStringLiteral(".nsz"), Qt::CaseInsensitive) ||
        base_filename.endsWith(QStringLiteral(".xci"), Qt::CaseInsensitive) ||
        base_filename.endsWith(QStringLiteral(".xcz"), Qt::CaseInsensitive)) {
        base_filename.chop(4);
    }
    base_filename += (game.real_extension.isEmpty() ? QStringLiteral(".nsp") : game.real_extension);

    current_download_path = dir.filePath(base_filename);
    current_part_path = current_download_path + QStringLiteral(".part");

    // Clean up any 0-byte leftover target file from older versions
    QFileInfo target_fi(current_download_path);
    if (target_fi.exists() && target_fi.size() == 0) {
        QFile::remove(current_download_path);
    }

    QFileInfo part_fi(current_part_path);
    resume_offset_bytes = (part_fi.exists() && part_fi.size() > 0) ? part_fi.size() : 0;
    expected_total_bytes = game.file_size_bytes;

    output_file = std::make_unique<QFile>(current_part_path);
    const QIODevice::OpenMode open_mode =
        (resume_offset_bytes > 0) ? (QIODevice::WriteOnly | QIODevice::Append)
                                  : (QIODevice::WriteOnly | QIODevice::Truncate);
    if (!output_file->open(open_mode)) {
        QMessageBox::warning(this, tr("Ошибка записи файла"),
            tr("Не удалось создать файл для сохранения:\n%1").arg(current_part_path));
        return;
    }

    const int raw_id = (game.id >= 10000000) ? (game.id - 10000000) : game.id;
    QString dl_url_str = QStringLiteral("https://stormgamesworld.ru/api/games/%1/download").arg(raw_id);
    if (game.extension_verified && !game.real_extension.isEmpty()) {
        QString ext_param = game.real_extension;
        ext_param.remove(QLatin1Char('.'));
        ext_param = ext_param.toLower();
        if (!ext_param.isEmpty()) {
            dl_url_str += QStringLiteral("?format=%1").arg(ext_param);
        }
    }
    const QUrl download_url(dl_url_str);
    if (download_url.scheme().compare(QStringLiteral("https"), Qt::CaseInsensitive) != 0) {
        output_file->close();
        QMessageBox::critical(this, tr("Ошибка безопасности"),
            tr("Загрузка разрешена только по защищённому протоколу HTTPS."));
        return;
    }
    QNetworkRequest req(download_url);
    req.setHeader(QNetworkRequest::UserAgentHeader,
                  QStringLiteral("STORM_SWITCH/%1 (Windows x64)")
                      .arg(QString::fromUtf8(Common::g_build_version)));
    // Use HTTP/1.1 for rock-solid multi-GB binary streaming without HTTP/2 window stalls
    req.setAttribute(QNetworkRequest::Http2AllowedAttribute, false);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setRawHeader("Connection", "keep-alive");
    req.setRawHeader("Accept-Encoding", "identity");
    if (resume_offset_bytes > 0) {
        req.setRawHeader("Range", QByteArray("bytes=") + QByteArray::number(resume_offset_bytes) + QByteArray("-"));
    }

    // I-01: Enforce strict TLS 1.2+ peer certificate verification.
    QSslConfiguration ssl_cfg = QSslConfiguration::defaultConfiguration();
    ssl_cfg.setPeerVerifyMode(QSslSocket::VerifyPeer);
    ssl_cfg.setProtocol(QSsl::TlsV1_2OrLater);
    req.setSslConfiguration(ssl_cfg);

    is_downloading = true;
    is_paused = false;
    headers_inspected = false;
    tls_error_occurred = false;
    expected_download_sha256 = NormalizeSha256Hex(game.sha256);
    current_download_game_id = game.id;
    download_write_buffer.clear();
    download_btn->setEnabled(false);
    pause_btn->setEnabled(true);
    pause_btn->setText(tr("Пауза"));
    pause_btn->setIcon(MakeDialogVectorIcon(DialogIcon::Pause, QColor(245, 158, 11), 16));
    cancel_btn->setEnabled(true);
    refresh_btn->setEnabled(false);
    if (resume_offset_bytes > 0 && expected_total_bytes > 0) {
        progress_bar->setValue(static_cast<int>(std::min<qint64>(99, (resume_offset_bytes * 100) / expected_total_bytes)));
        download_status_label->setText(tr("Возобновление загрузки с %1...").arg(StormFormat::ReadableByteSize(resume_offset_bytes)));
    } else {
        progress_bar->setValue(0);
        download_status_label->setText(tr("Подключение к серверу загрузки..."));
    }

    PopulateGameList(search_edit->text());

    download_timer.start();
    last_received_bytes = 0;
    last_speed_time = 0;
    current_speed_mbps = 0.0;

    download_reply = network_mgr->get(req);
    download_reply->setReadBufferSize(0);
    connect(download_reply, &QNetworkReply::sslErrors, this, [this](const QList<QSslError>& errors) {
        QStringList details;
        for (const auto& ssl_err : errors) {
            details.append(ssl_err.errorString());
        }
        LOG_ERROR(Frontend, "STORM GAMES WORLD TLS verification failed: {}",
                  details.join(QStringLiteral("; ")).toStdString());
        tls_error_occurred = true;
        if (download_reply) {
            download_reply->abort();
        }
    });
    connect(download_reply, &QNetworkReply::readyRead, this, &StormGamesWorldDialog::OnDownloadDataReady);
    connect(download_reply, &QNetworkReply::downloadProgress, this, &StormGamesWorldDialog::OnDownloadProgress);
    connect(download_reply, &QNetworkReply::finished, this, &StormGamesWorldDialog::OnDownloadReplyFinished);
}

void StormGamesWorldDialog::OnPauseResumeDownload() {
    if (is_downloading && download_reply) {
        is_paused = true;
        download_reply->abort();
    } else if (is_paused) {
        download_retry_count = 0;
        if (current_download_game_id > 0) {
            for (const auto bitand g : all_games) {
                if (g.id == current_download_game_id) {
                    StartDownloadForGame(g);
                    return;
                }
            }
        }
        OnStartDownload();
    }
}

void StormGamesWorldDialog::OnDownloadDataReady() {
    if (is_closing || !download_reply || !output_file || !output_file->isOpen()) return;

    if (!headers_inspected) {
        headers_inspected = true;
        const int http_code = download_reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (http_code == 200 && resume_offset_bytes > 0) {
            resume_offset_bytes = 0;
            output_file->close();
            std::ignore = output_file->open(QIODevice::WriteOnly | QIODevice::Truncate);
        }
        const QString hdr_sha256 = ExtractSha256FromReplyHeaders(download_reply);
        if (!hdr_sha256.isEmpty() && expected_download_sha256.isEmpty()) {
            expected_download_sha256 = hdr_sha256;
        }
        const QString disp = QString::fromUtf8(download_reply->rawHeader("Content-Disposition")).toLower();
        QString real_ext;
        if (disp.contains(QStringLiteral(".nsz"))) real_ext = QStringLiteral(".nsz");
        else if (disp.contains(QStringLiteral(".xcz"))) real_ext = QStringLiteral(".xcz");
        else if (disp.contains(QStringLiteral(".xci"))) real_ext = QStringLiteral(".xci");
        else if (disp.contains(QStringLiteral(".nsp"))) real_ext = QStringLiteral(".nsp");
        if (!real_ext.isEmpty() && !current_download_path.endsWith(real_ext, Qt::CaseInsensitive)) {
            if (current_download_path.endsWith(QStringLiteral(".nsp"), Qt::CaseInsensitive) ||
                current_download_path.endsWith(QStringLiteral(".nsz"), Qt::CaseInsensitive) ||
                current_download_path.endsWith(QStringLiteral(".xci"), Qt::CaseInsensitive) ||
                current_download_path.endsWith(QStringLiteral(".xcz"), Qt::CaseInsensitive)) {
                current_download_path.chop(4);
            }
            current_download_path += real_ext;
        }
    }

    download_write_buffer.append(download_reply->readAll());
    if (download_write_buffer.size() >= 1024 * 1024) {
        output_file->write(download_write_buffer);
        download_write_buffer.clear();
    }
}

static QString FormatRussianNumber(double value, int precision = 1) {
    QLocale ru(QLocale::Russian, QLocale::Russia);
    ru.setNumberOptions(QLocale::DefaultNumberOptions);
    QString str = ru.toString(value, 'f', precision);
    str.replace(QChar(0x00A0), QLatin1Char(' '));
    str.replace(QChar(0x202F), QLatin1Char(' '));
    return str;
}

void StormGamesWorldDialog::OnDownloadProgress(qint64 received, qint64 total) {
    if (is_closing) return;

    const qint64 full_received = resume_offset_bytes + received;
    const qint64 full_total = (total > 0) ? (resume_offset_bytes + total) : expected_total_bytes;
    if (full_total > expected_total_bytes) {
        expected_total_bytes = full_total;
    }

    int pct = 0;
    if (full_total > 0) {
        pct = static_cast<int>(std::clamp<qint64>((full_received * 100) / full_total, 0, 100));
        progress_bar->setValue(pct);
    }

    const qint64 elapsed = download_timer.elapsed();
    if (elapsed - last_speed_time > 400) {
        const qint64 bytes_delta = received - last_received_bytes;
        const qint64 time_delta = elapsed - last_speed_time;
        if (time_delta > 0 && bytes_delta >= 0) {
            current_speed_mbps = (static_cast<double>(bytes_delta) / (1024.0 * 1024.0)) / (static_cast<double>(time_delta) / 1000.0);
        }
        last_received_bytes = received;
        last_speed_time = elapsed;
    }

    const double rec_mb = static_cast<double>(full_received) / (1024.0 * 1024.0);
    const double tot_mb = full_total > 0 ? (static_cast<double>(full_total) / (1024.0 * 1024.0)) : 0.0;

    QString status;
    if (full_total > 0) {
        const double rem_mb = std::max(0.0, tot_mb - rec_mb);
        const int eta_sec = (current_speed_mbps > 0.05) ? static_cast<int>(rem_mb / current_speed_mbps) : 0;
        const int eta_min = eta_sec / 60;
        const int eta_rem = eta_sec % 60;

        const QString line1 = tr("Скачано: %1 МБ из %2 МБ (%3%)")
            .arg(FormatRussianNumber(rec_mb, 1))
            .arg(FormatRussianNumber(tot_mb, 1))
            .arg(pct);
        const QString line2 = tr("Скорость: %1 МБ/с • Осталось: %2 мин %3 сек")
            .arg(FormatRussianNumber(current_speed_mbps, 1))
            .arg(eta_min)
            .arg(eta_rem);
        status = QStringLiteral("%1\n%2").arg(line1, line2);
    } else {
        const QString line1 = tr("Скачано: %1 МБ").arg(FormatRussianNumber(rec_mb, 1));
        const QString line2 = tr("Скорость: %1 МБ/с").arg(FormatRussianNumber(current_speed_mbps, 1));
        status = QStringLiteral("%1\n%2").arg(line1, line2);
    }

    download_status_label->setText(status);
}

void StormGamesWorldDialog::OnCancelDownload() {
    is_paused = false;
    download_retry_count = 0;
    if (download_reply) {
        download_reply->abort();
    } else {
        if (!current_part_path.isEmpty() && QFile::exists(current_part_path)) {
            QFile::remove(current_part_path);
        }
        pause_btn->setEnabled(false);
        pause_btn->setText(tr("Пауза"));
    pause_btn->setIcon(MakeDialogVectorIcon(DialogIcon::Pause, QColor(245, 158, 11), 16));
        cancel_btn->setEnabled(false);
        progress_bar->setValue(0);
        download_status_label->setText(tr("Загрузка отменена и временный файл удален"));
        OnGameSelectionChanged();
    }
    download_write_buffer.clear();
}

void StormGamesWorldDialog::OnDownloadReplyFinished() {
    is_downloading = false;

    if (output_file && output_file->isOpen()) {
        if (!download_write_buffer.isEmpty()) {
            output_file->write(download_write_buffer);
            download_write_buffer.clear();
        }
        output_file->flush();
        output_file->close();
    }

    if (is_closing) {
        if (download_reply) {
            disconnect(download_reply, nullptr, nullptr, nullptr);
            download_reply->deleteLater();
            download_reply = nullptr;
        }
        return;
    }

    if (!download_reply) return;

    const auto err = download_reply->error();
    const auto err_str = download_reply->errorString();
    const int http_code = download_reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();

    download_reply->deleteLater();
    download_reply = nullptr;

    const qint64 part_size = QFileInfo(current_part_path).exists() ? QFileInfo(current_part_path).size() : 0;

    if (is_paused) {
        pause_btn->setEnabled(true);
        pause_btn->setText(tr("Продолжить"));
        pause_btn->setIcon(MakeDialogVectorIcon(DialogIcon::Play, QColor(16, 185, 129), 16));
        download_btn->setEnabled(true);
        download_btn->setText(tr("Докачать игру"));
        download_btn->setIcon(MakeDialogVectorIcon(DialogIcon::Play, Qt::white, 16));
        cancel_btn->setEnabled(true);
        refresh_btn->setEnabled(true);
        const double part_mb = static_cast<double>(part_size) / (1024.0 * 1024.0);
        download_status_label->setText(tr("Загрузка на паузе (сохранено %1). Нажмите «Продолжить» для докачки.").arg(StormFormat::ReadableByteSize(part_size)));
        PopulateGameList(search_edit->text());
        return;
    }

    const int finished_game_id = current_download_game_id;
    current_download_game_id = -1;
    pause_btn->setEnabled(false);
    pause_btn->setText(tr("Пауза"));
    pause_btn->setIcon(MakeDialogVectorIcon(DialogIcon::Pause, QColor(245, 158, 11), 16));
    cancel_btn->setEnabled(false);
    download_btn->setEnabled(true);
    refresh_btn->setEnabled(true);

    if (tls_error_occurred) {
        download_retry_count = 0;
        download_queue.clear();
        UpdateQueueStatusLabel();
        if (!current_part_path.isEmpty() && QFile::exists(current_part_path)) {
            QFile::remove(current_part_path);
        }
        progress_bar->setValue(0);
        download_status_label->setText(tr("Ошибка проверки TLS-сертификата сервера (загрузка заблокирована)"));
        QMessageBox::critical(this, tr("Ошибка безопасности TLS"),
            tr("Не удалось проверить TLS-сертификат сервера STORM GAMES WORLD.\nЗагрузка прервана для защиты от подмены файлов."));
    } else if (err == QNetworkReply::OperationCanceledError) {
        download_queue.clear();
        UpdateQueueStatusLabel();
        download_status_label->setText(tr("Загрузка отменена пользователем"));
        if (output_file) {
            output_file->remove();
        }
        if (!current_part_path.isEmpty() && QFile::exists(current_part_path)) {
            QFile::remove(current_part_path);
        }
        progress_bar->setValue(0);
    } else if ((err != QNetworkReply::NoError && http_code != 416) ||
               (expected_total_bytes > 0 && part_size < expected_total_bytes && http_code != 416)) {
        if (http_code != 404 && download_retry_count < 5 && part_size > 0) {
            ++download_retry_count;
            const int delay_sec = std::min(10, download_retry_count * 2);
            download_status_label->setText(
                tr("Сбой соединения (%1). Авто-докачка (попытка %2/5) через %3 сек...")
                    .arg(err_str).arg(download_retry_count).arg(delay_sec));
            QTimer::singleShot(delay_sec * 1000, this, [this, finished_game_id]() {
                if (!is_closing && !is_downloading && !is_paused) {
                    for (const auto bitand g : all_games) {
                        if (g.id == finished_game_id) {
                            StartDownloadForGame(g);
                            return;
                        }
                    }
                    OnStartDownload();
                }
            });
            return;
        }
        download_retry_count = 0;
        download_status_label->setText(tr("Ошибка загрузки: %1 (прогресс сохранен для докачки)").arg(err_str));
        QMessageBox::critical(this, tr("Сбой скачивания"),
            tr("Произошла ошибка при загрузке игры с сервера:\n%1\n\nСкачанная часть сохранена - вы можете продолжить докачку в любой момент.").arg(err_str));
    } else {
        download_retry_count = 0;
        if (!expected_download_sha256.isEmpty()) {
            download_status_label->setText(tr("Проверка целостности SHA-256..."));
            const QString actual_sha256 = ComputeFileSha256Hex(current_part_path);
            if (actual_sha256.isEmpty() ||
                actual_sha256.compare(expected_download_sha256, Qt::CaseInsensitive) != 0) {
                LOG_ERROR(Frontend,
                          "STORM GAMES WORLD SHA-256 mismatch for {}: expected={}, actual={}",
                          current_download_path.toStdString(),
                          expected_download_sha256.toStdString(),
                          actual_sha256.toStdString());
                if (QFile::exists(current_part_path)) {
                    QFile::remove(current_part_path);
                }
                progress_bar->setValue(0);
                download_status_label->setText(tr("Ошибка целостности SHA-256: файл отклонён"));
                QMessageBox::critical(this, tr("Ошибка целостности файла"),
                    tr("Контрольная сумма SHA-256 скачанного файла не совпадает с манифестом.\nФайл удалён для защиты безопасности."));
                PopulateGameList(search_edit->text());
                return;
            }
        }
        if (QFile::exists(current_download_path)) {
            QFile::remove(current_download_path);
        }
        QFile::rename(current_part_path, current_download_path);
        cached_dir_scan_time = 0;
        progress_bar->setValue(100);
        download_status_label->setText(tr("Загрузка успешно завершена! Файл сохранен в: %1").arg(current_download_path));

        emit GameDownloaded(current_download_path);

        if (!download_queue.empty()) {
            PopulateGameList(search_edit->text());
            StartNextQueuedDownload();
            return;
        }

        QMessageBox::information(this, tr("Загрузка завершена"),
            tr("Игра успешно скачана в папку:\n%1\n\nВы можете запустить её прямо сейчас или открыть папку с файлом.")
            .arg(current_download_path));
    }

    PopulateGameList(search_edit->text());
}

void StormGamesWorldDialog::UpdateTreeIconForKey(const QString& icon_key, const QPixmap& pix) {
    if (is_closing || icon_key.isEmpty() || pix.isNull()) {
        return;
    }
    const QIcon icon(pix.scaled(56, 56, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    row_icon_cache.insert(icon_key, icon);
    const auto it = row_items_by_icon_key.constFind(icon_key);
    if (it != row_items_by_icon_key.constEnd()) {
        for (QTreeWidgetItem* item : it.value()) {
            if (item) {
                item->setIcon(0, icon);
            }
        }
    }
}

static QString BuildEncodedSgwCoverUrl(const QString& raw_cover) {
    if (raw_cover.isEmpty()) {
        return {};
    }
    if (raw_cover.startsWith(QLatin1String("http"), Qt::CaseInsensitive)) {
        return raw_cover;
    }
    const qsizetype q_pos = raw_cover.indexOf(QLatin1Char('?'));
    const QString path_part = (q_pos >= 0) ? raw_cover.left(q_pos) : raw_cover;
    const QString query_part = (q_pos >= 0) ? raw_cover.mid(q_pos) : QString();
    const QString encoded_path = QString::fromUtf8(QUrl::toPercentEncoding(path_part, "/"));
    return QStringLiteral("https://stormgamesworld.ru") + encoded_path + query_part;
}

void StormGamesWorldDialog::StartAsyncRowIconsLoad(int generation) {
    Q_UNUSED(generation)
    if (is_closing) {
        return;
    }
    struct IconJob {
        QString key;
        QString cover_url;
    };
    QVector<IconJob> jobs;
    QSet<QString> seen;
    for (const auto& g : filtered_games) {
        const QString tid = g.serial_id.trimmed().remove(QStringLiteral("0x"), Qt::CaseInsensitive).toUpper();
        const QString key = (!tid.isEmpty() && tid != QStringLiteral("-"))
            ? tid
            : QStringLiteral("game_%1").arg(g.id);
        if (seen.contains(key) || row_icon_cache.contains(key)) {
            continue;
        }
        seen.insert(key);
        jobs.push_back({key, g.cover_url});
    }
    if (jobs.isEmpty()) {
        return;
    }

    const QString eden_cache = QString::fromStdString(
        Common::FS::PathToUTF8String(Common::FS::GetEdenPath(Common::FS::EdenPath::CacheDir)));
    const QString gl_dir = QDir(eden_cache).filePath(QStringLiteral("game_list"));
    const QString gl_icons_dir = QDir(gl_dir).filePath(QStringLiteral("icons"));
    const QString covers_dir = QDir(eden_cache).filePath(QStringLiteral("covers/switch"));
    QPointer<StormGamesWorldDialog> safe_this(this);

    std::ignore = QtConcurrent::run([safe_this, jobs = std::move(jobs), gl_dir, gl_icons_dir,
                                     covers_dir]() {
        struct LoadedIcon {
            QString key;
            QImage img;
        };
        QVector<LoadedIcon> loaded;
        QVector<PendingRowIconFetch> missing_remote;
        loaded.reserve(jobs.size());

        auto append_tid_cache_candidates = [&](QStringList& out, const QString& tid_upper) {
            const QString tid_lower = tid_upper.toLower();
            out.append(QDir(gl_icons_dir).filePath(tid_upper + QStringLiteral(".png")));
            out.append(QDir(gl_icons_dir).filePath(tid_lower + QStringLiteral(".png")));
            out.append(QDir(gl_dir).filePath(tid_upper + QStringLiteral(".jpeg")));
            out.append(QDir(gl_dir).filePath(tid_lower + QStringLiteral(".jpeg")));
            out.append(QDir(gl_dir).filePath(tid_upper + QStringLiteral(".jpg")));
            out.append(QDir(gl_dir).filePath(tid_upper + QStringLiteral(".png")));
            out.append(QDir(covers_dir).filePath(tid_upper + QStringLiteral(".jpg")));
            out.append(QDir(covers_dir).filePath(tid_lower + QStringLiteral(".jpg")));
            out.append(QDir(covers_dir).filePath(tid_upper + QStringLiteral(".png")));
        };

        for (const auto& job : jobs) {
            if (!safe_this) {
                return;
            }
            bool ok_tid = false;
            const u64 tid_val = job.key.toULongLong(&ok_tid, 16);
            const bool is_hex_tid = ok_tid && tid_val != 0 && job.key.size() == 16;

            QStringList local_candidates;
            append_tid_cache_candidates(local_candidates, job.key);
            QString base_tid_upper;
            if (is_hex_tid && (tid_val & 0x1FFFULL) != 0) {
                const u64 base_tid_val = tid_val & ~0x1FFFULL;
                base_tid_upper =
                    QStringLiteral("%1").arg(base_tid_val, 16, 16, QLatin1Char('0')).toUpper();
                append_tid_cache_candidates(local_candidates, base_tid_upper);
            }

            QImage img;
            for (const QString& path : local_candidates) {
                if (!QFile::exists(path)) {
                    continue;
                }
                QImageReader reader(path);
                reader.setAutoTransform(true);
                reader.setScaledSize(QSize(56, 56));
                img = reader.read();
                if (img.isNull()) {
                    QFile f(path);
                    if (f.open(QIODevice::ReadOnly)) {
                        const QImage decoded = StormImage::DecodeImageBytes(f.readAll());
                        if (!decoded.isNull()) {
                            img = decoded.scaled(56, 56, Qt::KeepAspectRatio,
                                                 Qt::SmoothTransformation);
                        }
                    }
                }
                if (!img.isNull()) {
                    break;
                }
            }
            if (!img.isNull()) {
                loaded.push_back({job.key, std::move(img)});
            } else {
                QStringList urls;
                auto add_url = [&](const QString& u) {
                    if (!u.isEmpty() && !urls.contains(u)) {
                        urls.append(u);
                    }
                };

                // 1. SGW server cover URL (supports WebP VP8/VP8L/VP8X+ALPH via StormImage)
                if (!job.cover_url.isEmpty()) {
                    add_url(BuildEncodedSgwCoverUrl(job.cover_url));
                }
                // 2. Verified CDN cover URL for TID
                add_url(GetVerifiedCoverUrlForTid(job.key));
                if (!base_tid_upper.isEmpty()) {
                    add_url(GetVerifiedCoverUrlForTid(base_tid_upper));
                }
                // 3. TitleDB official Nintendo eShop icon URL
                if (is_hex_tid && TitleDB::TitleDatabase::Instance().IsLoaded()) {
                    auto entry = TitleDB::TitleDatabase::Instance().Lookup(tid_val);
                    if ((!entry || entry->icon_url.empty()) && !base_tid_upper.isEmpty()) {
                        entry = TitleDB::TitleDatabase::Instance().Lookup(tid_val & ~0x1FFFULL);
                    }
                    if (entry && !entry->icon_url.empty()) {
                        add_url(QString::fromStdString(entry->icon_url));
                    }
                }
                // 4. Tinfoil & 5. GameTDB fallbacks
                if (is_hex_tid) {
                    const QString& lookup_tid =
                        base_tid_upper.isEmpty() ? job.key : base_tid_upper;
                    add_url(QStringLiteral("https://tinfoil.media/repo/db/icons/%1.jpg")
                                .arg(lookup_tid));
                    add_url(QStringLiteral("https://art.gametdb.com/switch/coverM/US/%1.jpg")
                                .arg(lookup_tid));
                    if (!base_tid_upper.isEmpty() && base_tid_upper != job.key) {
                        add_url(QStringLiteral("https://tinfoil.media/repo/db/icons/%1.jpg")
                                    .arg(job.key));
                        add_url(QStringLiteral("https://art.gametdb.com/switch/coverM/US/%1.jpg")
                                    .arg(job.key));
                    }
                }

                if (!urls.isEmpty()) {
                    missing_remote.push_back(
                        {job.key, std::move(urls), 0,
                         QDir(covers_dir).filePath(job.key + QStringLiteral(".jpg"))});
                }
            }
        }

        if (!safe_this) {
            return;
        }
        QMetaObject::invokeMethod(safe_this.data(), [safe_this, loaded = std::move(loaded),
                                                     missing_remote = std::move(missing_remote),
                                                     covers_dir]() mutable {
            if (!safe_this || safe_this->is_closing) {
                return;
            }
            for (const auto& entry : loaded) {
                const QIcon icon(QPixmap::fromImage(entry.img));
                safe_this->row_icon_cache.insert(entry.key, icon);
                const auto it = safe_this->row_items_by_icon_key.constFind(entry.key);
                if (it != safe_this->row_items_by_icon_key.constEnd()) {
                    for (QTreeWidgetItem* item : it.value()) {
                        if (item) {
                            item->setIcon(0, icon);
                        }
                    }
                }
            }
            if (!missing_remote.isEmpty()) {
                QDir().mkpath(covers_dir);
                QSet<QString> visible_keys;
                if (safe_this->games_tree && safe_this->games_tree->viewport()) {
                    const QRect vp_rect = safe_this->games_tree->viewport()->rect();
                    const int step = 20;
                    for (int y = 0; y <= vp_rect.height(); y += step) {
                        if (auto* vis_item = safe_this->games_tree->itemAt(QPoint(12, y))) {
                            const QString vk = vis_item->data(0, Qt::UserRole + 1).toString();
                            if (!vk.isEmpty()) {
                                visible_keys.insert(vk);
                            }
                        }
                    }
                }

                QVector<PendingRowIconFetch> visible_reqs;
                for (auto& req : missing_remote) {
                    if (safe_this->row_icon_cache.contains(req.key) ||
                        safe_this->row_icon_failed.contains(req.key) ||
                        safe_this->queued_row_icon_keys.contains(req.key)) {
                        continue;
                    }
                    safe_this->queued_row_icon_keys.insert(req.key);
                    if (visible_keys.contains(req.key)) {
                        visible_reqs.push_back(std::move(req));
                    } else {
                        safe_this->pending_row_icon_fetches.push_back(std::move(req));
                    }
                }
                for (auto it = visible_reqs.rbegin(); it != visible_reqs.rend(); ++it) {
                    safe_this->pending_row_icon_fetches.push_front(std::move(*it));
                }
                safe_this->DispatchNextRowIconFetch();
            }
        }, Qt::QueuedConnection);
    });
}

void StormGamesWorldDialog::DispatchNextRowIconFetch() {
    if (is_closing) {
        return;
    }
    constexpr int kMaxConcurrentRowIcons = 8;
    while (active_row_icon_replies.size() < kMaxConcurrentRowIcons &&
           !pending_row_icon_fetches.empty()) {
        PendingRowIconFetch job = std::move(pending_row_icon_fetches.front());
        pending_row_icon_fetches.pop_front();
        if (row_icon_cache.contains(job.key)) {
            queued_row_icon_keys.remove(job.key);
            continue;
        }
        if (job.url_index < 0 || job.url_index >= job.urls.size()) {
            queued_row_icon_keys.remove(job.key);
            row_icon_failed.insert(job.key);
            continue;
        }
        const QString current_url = job.urls[job.url_index];
        QNetworkRequest req{QUrl(current_url)};
        req.setHeader(QNetworkRequest::UserAgentHeader,
                      QStringLiteral("Mozilla/5.0 (Windows NT 10.0; Win64; x64) Chrome/122.0.0.0 Safari/537.36"));
        req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);
        req.setTransferTimeout(6000);
        QNetworkReply* reply = network_mgr->get(req);
        active_row_icon_replies.insert(reply);
        connect(reply, &QNetworkReply::finished, this, [this, reply, job]() mutable {
            active_row_icon_replies.remove(reply);
            if (is_closing) {
                reply->deleteLater();
                return;
            }
            if (reply->error() == QNetworkReply::OperationCanceledError) {
                queued_row_icon_keys.remove(job.key);
                reply->deleteLater();
                return;
            }
            QByteArray raw;
            if (reply->error() == QNetworkReply::NoError) {
                raw = reply->readAll();
            }
            reply->deleteLater();

            auto try_next_or_fail = [this](PendingRowIconFetch&& failed_job) {
                ++failed_job.url_index;
                if (failed_job.url_index < failed_job.urls.size()) {
                    pending_row_icon_fetches.push_back(std::move(failed_job));
                } else {
                    queued_row_icon_keys.remove(failed_job.key);
                    row_icon_failed.insert(failed_job.key);
                }
                DispatchNextRowIconFetch();
            };

            if (raw.size() > 100) {
                QPointer<StormGamesWorldDialog> safe_this(this);
                std::ignore = QtConcurrent::run([safe_this, raw, job]() mutable {
                    const QImage img = StormImage::DecodeImageBytes(raw);
                    if (!img.isNull()) {
                        img.save(job.cache_file, "JPG", 90);
                    }
                    if (!safe_this) {
                        return;
                    }
                    const QImage thumb = img.isNull()
                        ? QImage()
                        : img.scaled(56, 56, Qt::KeepAspectRatio, Qt::SmoothTransformation);
                    QMetaObject::invokeMethod(safe_this.data(), [safe_this, job = std::move(job),
                                                                 thumb]() mutable {
                        if (!safe_this || safe_this->is_closing) {
                            return;
                        }
                        if (!thumb.isNull()) {
                            const QIcon icon(QPixmap::fromImage(thumb));
                            safe_this->row_icon_cache.insert(job.key, icon);
                            safe_this->queued_row_icon_keys.remove(job.key);
                            const auto it = safe_this->row_items_by_icon_key.constFind(job.key);
                            if (it != safe_this->row_items_by_icon_key.constEnd()) {
                                for (QTreeWidgetItem* item : it.value()) {
                                    if (item) {
                                        item->setIcon(0, icon);
                                    }
                                }
                            }
                            safe_this->DispatchNextRowIconFetch();
                        } else {
                            ++job.url_index;
                            if (job.url_index < job.urls.size()) {
                                safe_this->pending_row_icon_fetches.push_back(std::move(job));
                            } else {
                                safe_this->queued_row_icon_keys.remove(job.key);
                                safe_this->row_icon_failed.insert(job.key);
                            }
                            safe_this->DispatchNextRowIconFetch();
                        }
                    }, Qt::QueuedConnection);
                });
            } else {
                try_next_or_fail(std::move(job));
            }
        });
    }
}

