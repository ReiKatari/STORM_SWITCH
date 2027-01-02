// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "storm_switch/main_window_internal.h"
#include "storm_switch/render/capture_controls_helper.h"

namespace {
QPointer<UpdateDialog> s_manual_update_dialog;
bool s_auto_update_prompt_shown = false;
} // namespace

void MainWindow::OnCheckUpdates(bool manual_check) {
    struct ReleaseInfo {
        QString tag_name;
        QString clean_tag;
        QString release_name;
        QString release_body;
        QString html_url;
        QString direct_zip_url;
        QString published_date;
        QString source_mirror;
        qint64 package_size_bytes{0};
        QString sha256;
        std::tuple<int, int, int> version{0, 0, 0};
        bool valid{false};
    };

    struct CheckContext {
        bool gh_done{false};
        bool sgw_done{false};
        bool handled{false};
        ReleaseInfo gh_rel{};
        ReleaseInfo sgw_rel{};
        QString gh_error{};
        QString sgw_error{};
        QPointer<UpdateDialog> dialog{};
    };

    auto wire_install_quit = [this](UpdateDialog* dlg) {
        if (!dlg) return;
        connect(dlg, &UpdateDialog::InstallReadyToQuit, this, [this]() {
            if (m_tray_icon) {
                m_tray_icon->hide();
            }
            if (emulation_running) {
                ShutdownGame();
            }
            close();
            QTimer::singleShot(0, qApp, &QCoreApplication::quit);
        });
    };

    auto parse_version_3 = [](const QString& ver_str) -> std::tuple<int, int, int> {
        QString clean = UpdateDialog::CleanVersion(ver_str);
        const auto list = clean.split(QLatin1Char('.'), Qt::SkipEmptyParts);
        int maj = list.size() > 0 ? list[0].toInt() : 0;
        int min = list.size() > 1 ? list[1].toInt() : 0;
        int bld = list.size() > 2 ? list[2].toInt() : 0;
        return {maj, min, bld};
    };

    const bool is_win11 = QOperatingSystemVersion::current() >= QOperatingSystemVersion(QOperatingSystemVersion::Windows, 10, 0, 22000);
    const QString preferred_token = is_win11 ? QStringLiteral("Windows11.zip") : QStringLiteral("Windows10.zip");

    auto ctx = std::make_shared<CheckContext>();

    if (manual_check) {
        if (!s_manual_update_dialog) {
            auto* dlg = new UpdateDialog(this);
            dlg->setAttribute(Qt::WA_DeleteOnClose, true);
            wire_install_quit(dlg);
            connect(dlg, &UpdateDialog::RetryRequested, this, [this]() {
                OnCheckUpdates(true);
            });
            s_manual_update_dialog = dlg;
            dlg->show();
        } else {
            s_manual_update_dialog->SetChecking();
            s_manual_update_dialog->raise();
            s_manual_update_dialog->activateWindow();
        }
        ctx->dialog = s_manual_update_dialog;
    }

    auto evaluate_releases = [this, ctx, manual_check, preferred_token, wire_install_quit]() {
        if (!ctx->gh_done || !ctx->sgw_done || ctx->handled) {
            return;
        }
        ctx->handled = true;

        ReleaseInfo best{};
        ReleaseInfo secondary{};
        if (ctx->sgw_rel.valid && ctx->gh_rel.valid) {
            if (ctx->sgw_rel.version >= ctx->gh_rel.version) {
                best = ctx->sgw_rel;
                secondary = ctx->gh_rel;
            } else {
                best = ctx->gh_rel;
                secondary = ctx->sgw_rel;
            }
            if (best.version == secondary.version) {
                if (best.release_body.trimmed().isEmpty() && !secondary.release_body.trimmed().isEmpty()) {
                    best.release_body = secondary.release_body;
                }
                if (best.published_date.isEmpty() && !secondary.published_date.isEmpty()) {
                    best.published_date = secondary.published_date;
                }
                if (best.package_size_bytes <= 0 && secondary.package_size_bytes > 0) {
                    best.package_size_bytes = secondary.package_size_bytes;
                }
                if (best.sha256.isEmpty() && !secondary.sha256.isEmpty()) {
                    best.sha256 = secondary.sha256;
                }
            }
        } else if (ctx->sgw_rel.valid) {
            best = ctx->sgw_rel;
        } else if (ctx->gh_rel.valid) {
            best = ctx->gh_rel;
        }

        const QString current_ver_str = UpdateDialog::CleanVersion(QString::fromStdString(Common::g_build_version));

        if (!best.valid) {
            if (manual_check && ctx->dialog) {
                QString err = ctx->gh_error;
                if (!ctx->sgw_error.isEmpty()) {
                    if (!err.isEmpty()) err += QStringLiteral(" | ");
                    err += ctx->sgw_error;
                }
                ctx->dialog->SetError(
                    tr("Failed to check for updates on GitHub and stormgamesworld.ru: %1").arg(err),
                    QStringLiteral("https://github.com/ReiKatari/STORM_SWITCH/releases/latest"));
            }
            return;
        }

        const bool is_newer = (UpdateDialog::CompareVersions(best.clean_tag, current_ver_str) > 0);
        if (!is_newer) {
            if (manual_check && ctx->dialog) {
                ctx->dialog->SetUpToDate(current_ver_str, best.source_mirror);
            }
            return;
        }

        if (!manual_check) {
            if (s_auto_update_prompt_shown || s_manual_update_dialog) {
                return;
            }
            const QString skipped = UpdateDialog::GetSkippedVersion();
            if (!skipped.isEmpty()) {
                if (UpdateDialog::CompareVersions(best.clean_tag, skipped) <= 0) {
                    return;
                }
                UpdateDialog::ClearSkippedVersion();
            }
        }

        QStringList download_urls;
        auto append_unique = [&download_urls](const QString& u) {
            if (!u.isEmpty() && !download_urls.contains(u)) {
                download_urls.push_back(u);
            }
        };

        const QString sgw_fallback = QStringLiteral("https://stormgamesworld.ru/uploads/programs/STORM_SWITCH/STORM_SWITCH_%1_%2")
                                         .arg(best.clean_tag, preferred_token);
        const QString gh_fallback = QStringLiteral("https://github.com/ReiKatari/STORM_SWITCH/releases/download/%1/STORM_SWITCH_%2_%3")
                                        .arg(best.tag_name.isEmpty() ? best.clean_tag : best.tag_name, best.clean_tag, preferred_token);

        append_unique(best.direct_zip_url);
        if (secondary.valid && secondary.version == best.version) {
            append_unique(secondary.direct_zip_url);
        }
        if (best.source_mirror == QStringLiteral("STORM GAMES WORLD")) {
            append_unique(sgw_fallback);
            append_unique(gh_fallback);
        } else {
            append_unique(gh_fallback);
            append_unique(sgw_fallback);
        }

        StormUpdateInfo info;
        info.current_version = current_ver_str;
        info.new_version = best.clean_tag;
        info.release_name = best.release_name;
        info.release_notes = best.release_body;
        info.source_mirror = best.source_mirror;
        info.published_date = best.published_date;
        info.package_size_bytes = best.package_size_bytes;
        info.sha256 = best.sha256;
        info.download_urls = download_urls;
        info.release_page_url = best.html_url.isEmpty()
            ? QStringLiteral("https://github.com/ReiKatari/STORM_SWITCH/releases/latest")
            : best.html_url;

        if (manual_check) {
            if (ctx->dialog) {
                ctx->dialog->SetUpdateAvailable(info);
            }
        } else {
            s_auto_update_prompt_shown = true;
            auto* auto_dlg = new UpdateDialog(info, this);
            auto_dlg->setAttribute(Qt::WA_DeleteOnClose, true);
            wire_install_quit(auto_dlg);
            auto_dlg->show();
        }
    };

    auto extract_asset_sha256 = [](const QJsonObject& aobj) -> QString {
        static const QRegularExpression hex64_rx(QStringLiteral("^[0-9a-f]{64}$"));
        for (const auto& k : {QStringLiteral("digest"), QStringLiteral("sha256"),
                              QStringLiteral("sha256sum"), QStringLiteral("checksum")}) {
            QString v = aobj.value(k).toString().trimmed();
            if (v.startsWith(QStringLiteral("sha256:"), Qt::CaseInsensitive)) {
                v = v.mid(7).trimmed();
            }
            v = v.toLower();
            if (hex64_rx.match(v).hasMatch()) {
                return v;
            }
        }
        return {};
    };

    // 1. Query GitHub API (using shared application QNetworkAccessManager)
    auto* shared_nam = StormNetwork::SharedManager();
    QNetworkRequest gh_req(QUrl(QStringLiteral("https://api.github.com/repos/ReiKatari/STORM_SWITCH/releases/latest")));
    gh_req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("STORM_SWITCH-Updater"));
    gh_req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    gh_req.setTransferTimeout(8000);

    auto* gh_reply = shared_nam->get(gh_req);
    connect(gh_reply, &QNetworkReply::sslErrors, this, [gh_reply](const QList<QSslError>&) {
        gh_reply->abort();
    });
    connect(gh_reply, &QNetworkReply::finished, this, [gh_reply, ctx, parse_version_3, preferred_token, evaluate_releases, extract_asset_sha256]() {
        gh_reply->deleteLater();
        ctx->gh_done = true;

        if (gh_reply->error() == QNetworkReply::NoError) {
            const QByteArray data = gh_reply->readAll();
            const QJsonDocument doc = QJsonDocument::fromJson(data);
            if (doc.isObject()) {
                const QJsonObject obj = doc.object();
                const QString tag_name = obj.value(QStringLiteral("tag_name")).toString().trimmed();
                const QString clean_tag = UpdateDialog::CleanVersion(tag_name);
                if (!clean_tag.isEmpty()) {
                    ctx->gh_rel.tag_name = tag_name;
                    ctx->gh_rel.clean_tag = clean_tag;
                    ctx->gh_rel.release_name = obj.value(QStringLiteral("name")).toString();
                    ctx->gh_rel.release_body = obj.value(QStringLiteral("body")).toString();
                    ctx->gh_rel.html_url = obj.value(QStringLiteral("html_url")).toString();
                    ctx->gh_rel.published_date = UpdateDialog::FormatIsoDateToRu(obj.value(QStringLiteral("published_at")).toString());
                    ctx->gh_rel.source_mirror = QStringLiteral("GitHub");
                    ctx->gh_rel.version = parse_version_3(clean_tag);
                    ctx->gh_rel.valid = true;

                    const QJsonArray assets_arr = obj.value(QStringLiteral("assets")).toArray();
                    for (const auto& item : assets_arr) {
                        const QJsonObject aobj = item.toObject();
                        const QString dl_url = aobj.value(QStringLiteral("browser_download_url")).toString();
                        const qint64 sz = aobj.value(QStringLiteral("size")).toInteger(0);
                        const QString digest_hex = extract_asset_sha256(aobj);
                        if (dl_url.endsWith(preferred_token, Qt::CaseInsensitive)) {
                            ctx->gh_rel.direct_zip_url = dl_url;
                            ctx->gh_rel.package_size_bytes = sz;
                            ctx->gh_rel.sha256 = digest_hex;
                            break;
                        }
                        if (ctx->gh_rel.direct_zip_url.isEmpty() && dl_url.endsWith(QStringLiteral(".zip"), Qt::CaseInsensitive)) {
                            ctx->gh_rel.direct_zip_url = dl_url;
                            ctx->gh_rel.package_size_bytes = sz;
                            ctx->gh_rel.sha256 = digest_hex;
                        }
                    }
                }
            }
        } else {
            ctx->gh_error = gh_reply->errorString();
        }
        evaluate_releases();
    });

    // 2. Query stormgamesworld.ru API in parallel (reusing shared QNetworkAccessManager)
    QNetworkRequest sgw_req(QUrl(QStringLiteral("https://stormgamesworld.ru/api/programs?repo=STORM_SWITCH")));
    sgw_req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("STORM_SWITCH-Updater"));
    sgw_req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    sgw_req.setTransferTimeout(8000);

    auto* sgw_reply = shared_nam->get(sgw_req);
    connect(sgw_reply, &QNetworkReply::sslErrors, this, [sgw_reply](const QList<QSslError>&) {
        sgw_reply->abort();
    });
    connect(sgw_reply, &QNetworkReply::finished, this, [sgw_reply, ctx, parse_version_3, preferred_token, evaluate_releases, extract_asset_sha256]() {
        sgw_reply->deleteLater();
        ctx->sgw_done = true;

        if (sgw_reply->error() == QNetworkReply::NoError) {
            const QByteArray data = sgw_reply->readAll();
            const QJsonDocument sgw_doc = QJsonDocument::fromJson(data);
            if (sgw_doc.isObject()) {
                QJsonArray rels;
                const auto root_obj = sgw_doc.object();
                if (root_obj.value(QStringLiteral("releases")).isArray()) {
                    rels = root_obj.value(QStringLiteral("releases")).toArray();
                } else if (root_obj.value(QStringLiteral("repositories")).isArray()) {
                    const auto repos = root_obj.value(QStringLiteral("repositories")).toArray();
                    if (!repos.isEmpty() && repos[0].isObject()) {
                        rels = repos[0].toObject().value(QStringLiteral("releases")).toArray();
                    }
                }

                ReleaseInfo best_sgw{};
                for (const auto& r_val : rels) {
                    if (!r_val.isObject()) continue;
                    const QJsonObject r_obj = r_val.toObject();
                    const QString s_tag = r_obj.value(QStringLiteral("version")).toString().trimmed();
                    const QString clean_s = UpdateDialog::CleanVersion(s_tag);
                    if (clean_s.isEmpty()) continue;
                    const auto s_tuple = parse_version_3(clean_s);
                    if (!best_sgw.valid || s_tuple > best_sgw.version) {
                        best_sgw = ReleaseInfo{};
                        best_sgw.tag_name = s_tag;
                        best_sgw.clean_tag = clean_s;
                        best_sgw.release_name = r_obj.value(QStringLiteral("title")).toString(QStringLiteral("STORM SWITCH %1").arg(clean_s));
                        best_sgw.release_body = r_obj.value(QStringLiteral("notes")).toString();
                        if (best_sgw.release_body.trimmed().isEmpty()) {
                            best_sgw.release_body = r_obj.value(QStringLiteral("body")).toString();
                        }
                        QString iso_pub = r_obj.value(QStringLiteral("publishedAt")).toString();
                        if (iso_pub.isEmpty()) {
                            iso_pub = r_obj.value(QStringLiteral("createdAt")).toString();
                        }
                        best_sgw.published_date = UpdateDialog::FormatIsoDateToRu(iso_pub);
                        best_sgw.html_url = QStringLiteral("https://stormgamesworld.ru/programs?repo=STORM_SWITCH");
                        best_sgw.source_mirror = QStringLiteral("STORM GAMES WORLD");
                        best_sgw.version = s_tuple;
                        best_sgw.valid = true;

                        const QJsonArray s_assets = r_obj.value(QStringLiteral("assets")).toArray();
                        for (const auto& a_it : s_assets) {
                            const QJsonObject a_obj = a_it.toObject();
                            const QString a_name = a_obj.value(QStringLiteral("name")).toString();
                            const QString a_dl = a_obj.value(QStringLiteral("downloadUrl")).toString();
                            const qint64 a_sz = a_obj.value(QStringLiteral("size")).toInteger(0);
                            const QString a_sha = extract_asset_sha256(a_obj);
                            if (a_name.endsWith(preferred_token, Qt::CaseInsensitive) && !a_dl.isEmpty()) {
                                best_sgw.direct_zip_url = a_dl;
                                best_sgw.package_size_bytes = a_sz;
                                best_sgw.sha256 = a_sha;
                                break;
                            }
                            if (best_sgw.direct_zip_url.isEmpty() && a_name.endsWith(QStringLiteral(".zip"), Qt::CaseInsensitive) && !a_dl.isEmpty()) {
                                best_sgw.direct_zip_url = a_dl;
                                best_sgw.package_size_bytes = a_sz;
                                best_sgw.sha256 = a_sha;
                            }
                        }
                        if (best_sgw.direct_zip_url.isEmpty()) {
                            best_sgw.direct_zip_url = QStringLiteral("https://stormgamesworld.ru/uploads/programs/STORM_SWITCH/STORM_SWITCH_%1_%2").arg(clean_s, preferred_token);
                        }
                    }
                }
                if (best_sgw.valid) {
                    ctx->sgw_rel = best_sgw;
                }
            }
        } else {
            ctx->sgw_error = sgw_reply->errorString();
        }
        evaluate_releases();
    });
}
void MainWindow::OnAbout() {
    AboutDialog aboutDialog(this);
    aboutDialog.exec();
}

void MainWindow::OnEdenDependencies() {
    DepsDialog depsDialog(this);
    depsDialog.exec();
}

void MainWindow::OnDataDialog() {
    if (emulation_running) {
        return;
    }
    DataDialog dataDialog(this);
    dataDialog.exec();

    // refresh stuff in case it was cleared
    OnGameListRefresh();
}

void MainWindow::OnToggleFilterBar() {
    game_list->SetFilterVisible(ui->action_Show_Filter_Bar->isChecked());
    if (ui->action_Show_Filter_Bar->isChecked())
        game_list->SetFilterFocus();
    else
        game_list->ClearFilter();
}

void MainWindow::OnToggleStatusBar() {
    statusBar()->setVisible(ui->action_Show_Status_Bar->isChecked());
    if (statusBar()->isVisible()) {
        UpdateStatusBarResponsiveVisibility();
    }
}

void MainWindow::OnTogglePerfOverlay() {
    if (!perf_overlay) return;
    if (ui->action_Show_Performance_Overlay->isChecked()) {
        perf_overlay->SetExpanded(true);
        perf_overlay->show();
    } else {
        perf_overlay->hide();
    }
}

void MainWindow::OnToggleInGameSidebar() {
    if (!perf_overlay) {
        perf_overlay = new PerformanceOverlay(this);
        connect(perf_overlay, &PerformanceOverlay::closed, perf_overlay,
                [this]() { ui->action_Show_Performance_Overlay->setChecked(false); });
    }
    perf_overlay->ToggleSidebar();
}


void MainWindow::OnQuickSave() {
    if (emulation_running && QtCommon::system && QtCommon::system->IsPoweredOn()) {
        const u64 title_id = QtCommon::system->GetApplicationProcessProgramID();
        if (title_id != 0) {
            QSettings settings;
            const QString slot_key =
                QStringLiteral("last_save_slot_%1").arg(title_id, 16, 16, QLatin1Char('0')).toUpper();
            settings.setValue(slot_key, 1);
        }
    }
    OnSaveStateSlot(1);
}


void MainWindow::OnQuickLoad() {
    if (!emulation_running || !QtCommon::system || !QtCommon::system->IsPoweredOn()) {
        OnLoadStateSlot(1);
        return;
    }

    const u64 title_id = QtCommon::system->GetApplicationProcessProgramID();
    if (title_id == 0) {
        OnLoadStateSlot(1);
        return;
    }

    QSettings settings;
    const QString slot_key = QStringLiteral("last_save_slot_%1").arg(title_id, 16, 16, QLatin1Char('0')).toUpper();
    const int saved_slot = settings.value(slot_key, 0).toInt();

    if (saved_slot >= 1 && saved_slot <= 10) {
        const auto path = Core::GetSaveStatePath(title_id, static_cast<u32>(saved_slot));
        std::error_code ec;
        if (std::filesystem::exists(path, ec)) {
            OnLoadStateSlot(saved_slot);
            return;
        }
    }

    // Otherwise scan slots 1..10 for the newest existing save state file (by last_write_time)
    int newest_slot = 1;
    std::filesystem::file_time_type newest_time{};
    bool found_any = false;

    for (int s = 1; s <= 10; ++s) {
        const auto path = Core::GetSaveStatePath(title_id, static_cast<u32>(s));
        std::error_code ec;
        if (std::filesystem::exists(path, ec)) {
            const auto ftime = std::filesystem::last_write_time(path, ec);
            if (!ec) {
                if (!found_any || ftime > newest_time) {
                    newest_time = ftime;
                    newest_slot = s;
                    found_any = true;
                }
            }
        }
    }

    OnLoadStateSlot(newest_slot);
}


void MainWindow::OnGameListRefresh() {
    StormGamesWorldDialog::StartBackgroundScanner();

    // Stop background workers and cover readers before resetting metadata cache once.
    game_list->CancelPopulate();
    GameCoverLoader::Instance().Clear();
    QtCommon::Game::ResetMetadata(false);

    game_list->SchedulePopulateAsync();

    SetFirmwareVersion();
}

void MainWindow::LaunchFirmwareApplet(u64 raw_program_id,
                                      std::optional<Service::NFP::CabinetMode> cabinet_mode) {
    auto const program_id = Service::AM::AppletProgramId(raw_program_id);
    auto result = FirmwareManager::VerifyFirmware(*QtCommon::system.get());
    using namespace QtCommon::StringLookup;
    switch (result) {
    case FirmwareManager::ErrorFirmwareMissing:
        QMessageBox::warning(this, tr("No firmware available"),
                             Lookup(FwCheckErrorFirmwareMissing));
        return;
    case FirmwareManager::ErrorFirmwareCorrupted:
        QMessageBox::warning(this, tr("Firmware Corrupted"), Lookup(FwCheckErrorFirmwareCorrupted));
        return;
    default:
        break;
    }
    auto bis_system = QtCommon::system->GetFileSystemController().GetSystemNANDContents();
    if (auto applet_nca =
            bis_system->GetEntry(u64(program_id), FileSys::ContentRecordType::Program);
        applet_nca) {
        if (auto const applet_id =
                [program_id] {
                    using namespace Service::AM;
                    switch (program_id) {
                    case AppletProgramId::OverlayDisplay:
                        return AppletId::OverlayDisplay;
                    case AppletProgramId::QLaunch:
                        return AppletId::QLaunch;
                    case AppletProgramId::Starter:
                        return AppletId::Starter;
                    case AppletProgramId::Auth:
                        return AppletId::Auth;
                    case AppletProgramId::Cabinet:
                        return AppletId::Cabinet;
                    case AppletProgramId::Controller:
                        return AppletId::Controller;
                    case AppletProgramId::DataErase:
                        return AppletId::DataErase;
                    case AppletProgramId::Error:
                        return AppletId::Error;
                    case AppletProgramId::NetConnect:
                        return AppletId::NetConnect;
                    case AppletProgramId::ProfileSelect:
                        return AppletId::ProfileSelect;
                    case AppletProgramId::SoftwareKeyboard:
                        return AppletId::SoftwareKeyboard;
                    case AppletProgramId::MiiEdit:
                        return AppletId::MiiEdit;
                    case AppletProgramId::Web:
                        return AppletId::Web;
                    case AppletProgramId::Shop:
                        return AppletId::Shop;
                    case AppletProgramId::PhotoViewer:
                        return AppletId::PhotoViewer;
                    case AppletProgramId::Settings:
                        return AppletId::Settings;
                    case AppletProgramId::OfflineWeb:
                        return AppletId::OfflineWeb;
                    case AppletProgramId::LoginShare:
                        return AppletId::LoginShare;
                    case AppletProgramId::WebAuth:
                        return AppletId::WebAuth;
                    case AppletProgramId::MyPage:
                        return AppletId::MyPage;
                    default:
                        return AppletId::None;
                    }
                }();
            applet_id != Service::AM::AppletId::None) {
            QtCommon::system->GetFrontendAppletHolder().SetCurrentAppletId(applet_id);
            if (cabinet_mode)
                QtCommon::system->GetFrontendAppletHolder().SetCabinetMode(*cabinet_mode);
            // ?
            auto const filename = QString::fromStdString((applet_nca->GetFullPath()));
            UISettings::values.roms_path = QFileInfo(filename).path().toStdString();
            BootGame(filename, LibraryAppletParameters(u64(program_id), applet_id));
        } else {
            QMessageBox::warning(this, tr("Unknown applet"),
                                 tr("Applet doesn't map to a known value."));
        }
    } else {
        QMessageBox::warning(this, tr("Record not found"),
                             tr("Applet not found. Please reinstall firmware."));
    }
}

void MainWindow::OnCreateHomeMenuDesktopShortcut() {
    QtCommon::Game::CreateHomeMenuShortcut(QtCommon::Game::ShortcutTarget::Desktop);
}

void MainWindow::OnCreateHomeMenuApplicationMenuShortcut() {
    QtCommon::Game::CreateHomeMenuShortcut(QtCommon::Game::ShortcutTarget::Applications);
}

void MainWindow::OnCaptureScreenshot() {
    if (QtCommon::emu_thread == nullptr || !emulation_running || !QtCommon::system ||
        !QtCommon::system->IsPoweredOn() || !render_window) {
        return;
    }

    const bool was_paused = !QtCommon::emu_thread->IsRunning();
    const u64 title_id = QtCommon::system->GetApplicationProcessProgramID();
    auto screenshot_dir = Common::FS::GetStormPath(Common::FS::StormPath::ScreenshotsDir);
    const QString game_folder = !current_game_path.isEmpty()
                                    ? CaptureControlsHelper::CleanGameFolderName(current_game_path)
                                    : CaptureControlsHelper::GetActiveGameFolderName();
    if (!game_folder.isEmpty()) {
        screenshot_dir /= Common::FS::ToU8String(game_folder.toStdString());
    }
    const auto screenshot_path = QString::fromStdString(Common::FS::PathToUTF8String(screenshot_dir));
    const auto date =
        QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd_hh-mm-ss-zzz"));
    QString filename = QStringLiteral("%1/%2_%3.png")
                           .arg(screenshot_path)
                           .arg(title_id, 16, 16, QLatin1Char{'0'})
                           .arg(date);

    if (!Common::FS::CreateDirs(screenshot_dir)) {
        return;
    }

#ifdef _WIN32
    if (UISettings::values.enable_screenshot_save_as) {
        if (!was_paused) {
            OnPauseGame();
        }
        filename = QFileDialog::getSaveFileName(this, tr("Capture Screenshot"), filename,
                                                tr("PNG Image (*.png)"));
        if (!was_paused) {
            OnStartGame();
        }
        if (filename.isEmpty()) {
            return;
        }
    }
#endif

    QPointer<MainWindow> safe_this(this);
    render_window->CaptureFrame([safe_this, filename](const QImage& frame) {
        if (!safe_this) {
            return;
        }
        QThreadPool::globalInstance()->start([safe_this, filename, frame]() {
            bool saved_ok = false;
            if (!frame.isNull()) {
                const QByteArray utf8_bytes = filename.toUtf8();
                const std::filesystem::path out_path{Common::FS::ToU8String(
                    std::string_view(utf8_bytes.constData(), static_cast<std::size_t>(utf8_bytes.size())))};
                std::ignore = Common::FS::CreateParentDirs(out_path);
                QFile out_file(filename);
                if (out_file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                    saved_ok = frame.save(&out_file, "PNG");
                    out_file.close();
                }
                if (saved_ok) {
                    LOG_INFO(Frontend, "Screenshot saved to \"{}\"",
                             Common::FS::PathToUTF8String(out_path));
                } else {
                    LOG_ERROR(Frontend, "Failed to save screenshot to \"{}\"",
                              Common::FS::PathToUTF8String(out_path));
                }
            } else {
                LOG_ERROR(Frontend, "Failed to capture screenshot frame");
            }

            QMetaObject::invokeMethod(
                qApp,
                [safe_this, filename, saved_ok]() {
                    if (!safe_this) {
                        return;
                    }
                    const QString sc_sub = QFileInfo(filename).fileName();
                    if (saved_ok) {
                        const QString sc_title = StormLang11(
                            QStringLiteral("СКРИНШОТ СОХРАНЁН"),
                            QStringLiteral("SCREENSHOT CAPTURED"),
                            QStringLiteral("SCREENSHOT GESPEICHERT"),
                            QStringLiteral("CAPTURE D'ÉCRAN ENREGISTRÉE"),
                            QStringLiteral("CAPTURA DE PANTALLA GUARDADA"),
                            QStringLiteral("SCREENSHOT SALVATO"),
                            QStringLiteral("CAPTURA DE ECRÃ GUARDADA"),
                            QStringLiteral("屏幕截图已保存"),
                            QStringLiteral("スクリーンショット保存完了"),
                            QStringLiteral("스크린샷 저장됨"),
                            QStringLiteral("تم حفظ لقطة الشاشة"));
                        safe_this->statusBar()->showMessage(
                            sc_title + QStringLiteral(": ") + sc_sub, 4000);
                        if (safe_this->in_game_notification) {
                            safe_this->in_game_notification->ShowNotification(
                                sc_title, sc_sub, QColor(56, 189, 248), QString{}, 2800);
                        }
                    } else {
                        const QString err_title = StormLang(
                            QStringLiteral("ОШИБКА СОХРАНЕНИЯ СКРИНШОТА"),
                            QStringLiteral("SCREENSHOT SAVE FAILED"));
                        safe_this->statusBar()->showMessage(
                            err_title + QStringLiteral(": ") + sc_sub, 5000);
                        if (safe_this->in_game_notification) {
                            safe_this->in_game_notification->ShowNotification(
                                err_title, sc_sub, QColor(239, 68, 68), QString{}, 3600);
                        }
                    }
                },
                Qt::QueuedConnection);
        });
    });

    if (QtCommon::system->IsPaused() || was_paused) {
        QtCommon::system->GPU().RefreshPresent();
    }
}

#ifdef ENABLE_UPDATE_CHECKER
void MainWindow::OnEmulatorUpdateAvailable() {
    std::optional<Common::Net::Release> version = update_future.result();
    if (!version)
        return;

    auto parse_ver = [](std::string s) {
        while (!s.empty() && (s.front() == 'v' || s.front() == 'V' || s.front() == ' ')) {
            s.erase(s.begin());
        }
        std::vector<int> parts;
        std::string cur;
        for (unsigned char c : s) {
            if (c >= '0' && c <= '9') {
                cur += static_cast<char>(c);
            } else if (c == '.') {
                if (!cur.empty()) {
                    try {
                        parts.push_back(std::stoi(cur));
                    } catch (const std::exception& e) {
                        LOG_DEBUG(Frontend, "Update version component '{}' parse failed: {}", cur, e.what());
                        parts.push_back(0);
                    }
                    cur.clear();
                }
            }
        }
        if (!cur.empty()) {
            try {
                parts.push_back(std::stoi(cur));
            } catch (const std::exception& e) {
                LOG_DEBUG(Frontend, "Update trailing version component '{}' parse failed: {}", cur, e.what());
                parts.push_back(0);
            }
        }
        while (parts.size() < 3) parts.push_back(0);
        return parts;
    };

    const auto remote_p = parse_ver(version->tag);
    const auto local_p = parse_ver(std::string{Common::g_build_version});
    bool is_newer = false;
    for (size_t i = 0; i < std::max(remote_p.size(), local_p.size()); ++i) {
        const int r = i < remote_p.size() ? remote_p[i] : 0;
        const int l = i < local_p.size() ? local_p[i] : 0;
        if (r > l) { is_newer = true; break; }
        if (r < l) { is_newer = false; break; }
    }
    if (!is_newer)
        return;

    const QString clean_remote = UpdateDialog::CleanVersion(QString::fromStdString(version->tag));
    if (s_auto_update_prompt_shown || s_manual_update_dialog) {
        return;
    }
    const QString skipped = UpdateDialog::GetSkippedVersion();
    if (!skipped.isEmpty()) {
        if (UpdateDialog::CompareVersions(clean_remote, skipped) <= 0) {
            return;
        }
        UpdateDialog::ClearSkippedVersion();
    }

    s_auto_update_prompt_shown = true;
    UpdateDialog dialog(version.value(), this);
    connect(&dialog, &UpdateDialog::InstallReadyToQuit, this, [this]() {
        if (m_tray_icon) {
            m_tray_icon->hide();
        }
        if (emulation_running) {
            ShutdownGame();
        }
        close();
        QTimer::singleShot(0, qApp, &QCoreApplication::quit);
    });
    dialog.exec();
}
#endif

void MainWindow::UpdateWindowTitle(std::string_view filename, std::string_view display_version,

                                   std::string_view internal_version, std::string_view gpu_vendor) {

    // A-06: fallback for local builds without a tag is the engine version, not a frozen literal.
    const QString build_ver = QString::fromUtf8(Common::g_build_version).isEmpty()
                                  ? QString::fromUtf8(Core::StormEngine::STORM_ENGINE_VERSION)
                                  : QString::fromUtf8(Common::g_build_version);
    const QString strict_idle_title = QStringLiteral("STORM SWITCH %1").arg(build_ver);

    const bool no_game = filename.empty() ||
                         filename == "0000000000000000" ||
                         filename.find("0000000000000000") != std::string_view::npos ||
                         filename.find("BID:") != std::string_view::npos ||
                         (QtCommon::system && !QtCommon::system->IsPoweredOn());

    if (no_game) {

        setWindowTitle(strict_idle_title);

        if (m_tray_header_action) {
            const QString ready_str = StormLangStorm11(
                QStringLiteral("Готов к работе"), QStringLiteral("Ready"), QStringLiteral("Bereit"),
                QStringLiteral("Prêt"), QStringLiteral("就绪"), QStringLiteral("준비 완료"),
                QStringLiteral("準備完了"), QStringLiteral("Listo"), QStringLiteral("Pronto"),
                QStringLiteral("Pronto"), QStringLiteral("तैयार"));
            m_tray_header_action->setText(QStringLiteral("STORM SWITCH - %1").arg(ready_str));
        }
    } else {
        const std::string upper_gpu = QString::fromStdString(std::string{gpu_vendor}).toUpper().toStdString();
        const auto run_title = [filename, display_version, internal_version, upper_gpu]() {
            std::string disp_ver = std::string{display_version};
            if (disp_ver.empty()) {
                disp_ver = "1.0.0";
            }
            std::string intern_ver = std::string{internal_version};
            if (intern_ver.empty()) {
                intern_ver = "0";
            }
            return fmt::format("STORM SWITCH {} | {} | {} | {} | {}",
                               Common::g_build_version,
                               filename,
                               disp_ver,
                               intern_ver,
                               upper_gpu.empty() ? "GPU" : upper_gpu);
        }();
        setWindowTitle(QString::fromStdString(run_title));
        if (m_tray_header_action) {
            const QString in_game_str = StormLangStorm11(
                QStringLiteral("В игре"), QStringLiteral("In Game"), QStringLiteral("Im Spiel"),
                QStringLiteral("En jeu"), QStringLiteral("游戏中"), QStringLiteral("게임 중"),
                QStringLiteral("ゲーム中"), QStringLiteral("En juego"), QStringLiteral("In gioco"),
                QStringLiteral("No jogo"), QStringLiteral("खेल में"));
            m_tray_header_action->setText(QStringLiteral("STORM SWITCH - %1: %2").arg(
                in_game_str, QString::fromUtf8(filename.data(), static_cast<int>(filename.size()))));
        }
    }
}

