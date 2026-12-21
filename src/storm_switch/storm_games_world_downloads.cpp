// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "storm_switch/storm_games_world_internal.h"

void StormGamesWorldDialog::OnSearchFilterChanged(const QString bitand query) {
    PopulateGameList(query);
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

static QString ExtractInternalVersion(const QString& title, const QString& version_str) {
    // 1. Look for explicit [v655360] or (655360) or [655360] in title
    static const QRegularExpression re_title(QStringLiteral(R"([\[\(vV]?(\d{5,8})[\]\)]?)"));
    QRegularExpressionMatchIterator it = re_title.globalMatch(title);
    while (it.hasNext()) {
        const QRegularExpressionMatch match = it.next();
        const QString num = match.captured(1);
        if (num.length() >= 5 && num.length() <= 8) {
            return num;
        }
    }

    // 2. Compute from version_str e.g. "1.0.10" or "v1.2.3"
    QString clean_v = version_str;
    if (clean_v.startsWith(QLatin1Char('v'), Qt::CaseInsensitive)) {
        clean_v.remove(0, 1);
    }
    const QStringList parts = clean_v.trimmed().split(QLatin1Char('.'));
    if (parts.size() >= 3) {
        bool ok1 = false, ok2 = false, ok3 = false;
        const int major = parts[0].toInt(&ok1);
        const int minor = parts[1].toInt(&ok2);
        const int patch = parts[2].toInt(&ok3);
        if (ok1 && ok2 && ok3) {
            quint32 internal_ver = ((quint32)std::max(0, major - 1) * 655360) +
                                   ((quint32)minor * 655360) +
                                   ((quint32)patch * 65536);
            if (internal_ver == 0 && (major > 1 || minor > 0 || patch > 0)) {
                internal_ver = static_cast<quint32>(patch) * 65536;
            }
            return QString::number(internal_ver);
        }
    } else if (parts.size() == 2) {
        bool ok1 = false, ok2 = false;
        const int major = parts[0].toInt(&ok1);
        const int minor = parts[1].toInt(&ok2);
        if (ok1 && ok2) {
            const quint32 internal_ver = ((quint32)std::max(0, major - 1) * 655360) + ((quint32)minor * 65536);
            return QString::number(internal_ver);
        }
    }
    return QStringLiteral("0");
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
    const QString int_ver = ExtractInternalVersion(game.title, game.version);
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
