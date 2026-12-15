// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "storm_switch/main_window_internal.h"

void MainWindow::AmiiboSettingsShowDialog(const Core::Frontend::CabinetParameters& parameters,
                                          std::shared_ptr<Service::NFC::NfcDevice> nfp_device) {
    cabinet_applet =
        new QtAmiiboSettingsDialog(this, parameters, input_subsystem.get(), nfp_device);
    SCOPE_EXIT {
        cabinet_applet->deleteLater();
        cabinet_applet = nullptr;
    };

    cabinet_applet->setWindowFlags(Qt::Dialog | Qt::CustomizeWindowHint | Qt::WindowStaysOnTopHint |
                                   Qt::WindowTitleHint | Qt::WindowSystemMenuHint);
    cabinet_applet->setWindowModality(Qt::WindowModal);

    if (cabinet_applet->exec() == QDialog::Rejected) {
        emit AmiiboSettingsFinished(false, {});
        return;
    }
    if (!QtCommon::system || QtCommon::system->IsShuttingDown() || m_is_closing_window) {
        emit AmiiboSettingsFinished(false, {});
        return;
    }
    emit AmiiboSettingsFinished(true, cabinet_applet->GetName());
}

void MainWindow::AmiiboSettingsRequestExit() {
    if (cabinet_applet) {
        cabinet_applet->reject();
    }
}

void MainWindow::ControllerSelectorReconfigureControllers(
    const Core::Frontend::ControllerParameters& parameters) {
    const bool was_fullscreen = isFullScreen();
    if (was_fullscreen) {
        showNormal();
    }
    controller_applet =
        new QtControllerSelectorDialog(this, parameters, input_subsystem.get(), *QtCommon::system);
    SCOPE_EXIT {
        controller_applet->deleteLater();
        controller_applet = nullptr;
        if (was_fullscreen) {
            showFullScreen();
        }
    };

    controller_applet->setWindowFlags(Qt::Dialog | Qt::CustomizeWindowHint |
                                      Qt::WindowStaysOnTopHint | Qt::WindowTitleHint |
                                      Qt::WindowSystemMenuHint);
    controller_applet->setWindowModality(Qt::WindowModal);
    bool is_success = controller_applet->exec() != QDialog::Rejected;
    if (!QtCommon::system || QtCommon::system->IsShuttingDown() || m_is_closing_window) {
        emit ControllerSelectorReconfigureFinished(false);
        return;
    }
    // Don't forget to apply settings.
    QtCommon::system->HIDCore().DisableAllControllerConfiguration();
    QtCommon::system->ApplySettings();
    config->SaveAllValues();

    UpdateStatusButtons();

    emit ControllerSelectorReconfigureFinished(is_success);
}

void MainWindow::ControllerSelectorRequestExit() {
    if (controller_applet) {
        controller_applet->reject();
    }
}

void MainWindow::ProfileSelectorSelectProfile(
    const Core::Frontend::ProfileSelectParameters& parameters) {
    const bool was_fullscreen = isFullScreen();
    if (was_fullscreen) {
        showNormal();
    }
    profile_select_applet = new QtProfileSelectionDialog(*QtCommon::system, this, parameters);
    SCOPE_EXIT {
        profile_select_applet->deleteLater();
        profile_select_applet = nullptr;
        if (was_fullscreen) {
            showFullScreen();
        }
    };

    profile_select_applet->setWindowFlags(Qt::Dialog | Qt::CustomizeWindowHint |
                                          Qt::WindowStaysOnTopHint | Qt::WindowTitleHint |
                                          Qt::WindowSystemMenuHint | Qt::WindowCloseButtonHint);
    profile_select_applet->setWindowModality(Qt::WindowModal);
    if (profile_select_applet->exec() == QDialog::Rejected) {
        emit ProfileSelectorFinishedSelection(std::nullopt);
        return;
    }
    if (!QtCommon::system || QtCommon::system->IsShuttingDown() || m_is_closing_window) {
        emit ProfileSelectorFinishedSelection(std::nullopt);
        return;
    }
    const auto uuid = QtCommon::system->GetProfileManager().GetUser(
        static_cast<std::size_t>(profile_select_applet->GetIndex()));
    if (!uuid.has_value()) {
        emit ProfileSelectorFinishedSelection(std::nullopt);
        return;
    }

    emit ProfileSelectorFinishedSelection(uuid);
}

void MainWindow::ProfileSelectorRequestExit() {
    if (profile_select_applet) {
        profile_select_applet->reject();
    }
}

void MainWindow::SoftwareKeyboardInitialize(
    bool is_inline, Core::Frontend::KeyboardInitializeParameters initialize_parameters) {
    if (software_keyboard) {
        LOG_ERROR(Frontend, "The software keyboard is already initialized!");
        return;
    }

    software_keyboard = new QtSoftwareKeyboardDialog(render_window, *QtCommon::system, is_inline,
                                                     std::move(initialize_parameters));

    if (is_inline) {
        connect(
            software_keyboard, &QtSoftwareKeyboardDialog::SubmitInlineText, this,
            [this](Service::AM::Frontend::SwkbdReplyType reply_type, std::u16string submitted_text,
                   s32 cursor_position) {
                emit SoftwareKeyboardSubmitInlineText(reply_type, submitted_text, cursor_position);
            },
            Qt::QueuedConnection);
    } else {
        connect(
            software_keyboard, &QtSoftwareKeyboardDialog::SubmitNormalText, this,
            [this](Service::AM::Frontend::SwkbdResult result, std::u16string submitted_text,
                   bool confirmed) {
                emit SoftwareKeyboardSubmitNormalText(result, submitted_text, confirmed);
            },
            Qt::QueuedConnection);
    }
}

void MainWindow::SoftwareKeyboardShowNormal() {
    if (!software_keyboard) {
        LOG_ERROR(Frontend, "The software keyboard is not initialized!");
        return;
    }

    const auto& layout = render_window->GetFramebufferLayout();

    const auto x = layout.screen.left;
    const auto y = layout.screen.top;
    const auto w = layout.screen.GetWidth();
    const auto h = layout.screen.GetHeight();
    const auto scale_ratio = devicePixelRatioF();

    software_keyboard->ShowNormalKeyboard(render_window->mapToGlobal(QPoint(x, y) / scale_ratio),
                                          QSize(w, h) / scale_ratio);
}

void MainWindow::SoftwareKeyboardShowTextCheck(
    Service::AM::Frontend::SwkbdTextCheckResult text_check_result,
    std::u16string text_check_message) {
    if (!software_keyboard) {
        LOG_ERROR(Frontend, "The software keyboard is not initialized!");
        return;
    }

    software_keyboard->ShowTextCheckDialog(text_check_result, text_check_message);
}

void MainWindow::SoftwareKeyboardShowInline(
    Core::Frontend::InlineAppearParameters appear_parameters) {
    if (!software_keyboard) {
        LOG_ERROR(Frontend, "The software keyboard is not initialized!");
        return;
    }

    const auto& layout = render_window->GetFramebufferLayout();

    const auto x =
        static_cast<int>(layout.screen.left + (0.5f * layout.screen.GetWidth() *
                                               ((2.0f * appear_parameters.key_top_translate_x) +
                                                (1.0f - appear_parameters.key_top_scale_x))));
    const auto y =
        static_cast<int>(layout.screen.top + (layout.screen.GetHeight() *
                                              ((2.0f * appear_parameters.key_top_translate_y) +
                                               (1.0f - appear_parameters.key_top_scale_y))));
    const auto w = static_cast<int>(layout.screen.GetWidth() * appear_parameters.key_top_scale_x);
    const auto h = static_cast<int>(layout.screen.GetHeight() * appear_parameters.key_top_scale_y);
    const auto scale_ratio = devicePixelRatioF();

    software_keyboard->ShowInlineKeyboard(std::move(appear_parameters),
                                          render_window->mapToGlobal(QPoint(x, y) / scale_ratio),
                                          QSize(w, h) / scale_ratio);
}

void MainWindow::SoftwareKeyboardHideInline() {
    if (!software_keyboard) {
        LOG_ERROR(Frontend, "The software keyboard is not initialized!");
        return;
    }

    software_keyboard->HideInlineKeyboard();
}

void MainWindow::SoftwareKeyboardInlineTextChanged(
    Core::Frontend::InlineTextParameters text_parameters) {
    if (!software_keyboard) {
        LOG_ERROR(Frontend, "The software keyboard is not initialized!");
        return;
    }

    software_keyboard->InlineTextChanged(std::move(text_parameters));
}

void MainWindow::SoftwareKeyboardExit() {
    if (!software_keyboard) {
        return;
    }

    software_keyboard->ExitKeyboard();

    software_keyboard = nullptr;
}

void MainWindow::WebBrowserOpenWebPage(const std::string& main_url,
                                       const std::string& additional_args, bool is_local) {
#ifdef YUZU_USE_QT_WEB_ENGINE
    // Raw input breaks with the web applet, Disable web applets if enabled
    if (Settings::values.disable_web_applet || Settings::values.enable_raw_input ||
        m_is_closing_window) {
        emit WebBrowserClosed(Service::AM::Frontend::WebExitReason::WindowClosed,
                              "http://localhost/");
        return;
    }

    // A-11: clean up any prior unfinished session without nested processEvents loops
    if (web_applet || web_applet_extract_watcher) {
        WebBrowserFinishSession(web_applet_session_id, false);
    }

    const u64 session_id = ++web_applet_session_id;
    web_applet = new QtNXWebEngineView(this, *QtCommon::system, input_subsystem.get());

    ui->action_Pause->setEnabled(false);
    ui->action_Restart->setEnabled(false);
    ui->action_Stop->setEnabled(false);

    if (is_local && !Common::FS::Exists(main_url)) {
        web_applet_progress = new QProgressDialog(this);
        web_applet_progress->setLabelText(tr("Loading Web Applet..."));
        web_applet_progress->setRange(0, 0);
        web_applet_progress->setWindowModality(Qt::NonModal);
        connect(web_applet_progress, &QProgressDialog::canceled, this,
                &MainWindow::WebBrowserRequestExit);
        web_applet_progress->show();

        if (web_applet_extract_future.isRunning()) {
            web_applet_extract_future.waitForFinished();
        }
        QPointer<MainWindow> safe_this(this);
        web_applet_extract_watcher = new QFutureWatcher<void>(this);
        connect(web_applet_extract_watcher, &QFutureWatcher<void>::finished, this,
                [safe_this, session_id, main_url, additional_args, is_local] {
                    if (safe_this) {
                        safe_this->WebBrowserShowPage(session_id, main_url, additional_args,
                                                      is_local);
                    }
                });

        web_applet_extract_future = QtConcurrent::run([safe_this] {
            if (safe_this) {
                emit safe_this->WebBrowserExtractOfflineRomFS();
            }
        });
        web_applet_extract_watcher->setFuture(web_applet_extract_future);
        return;
    }

    WebBrowserShowPage(session_id, main_url, additional_args, is_local);
#else
    // Utilize the same fallback as the default web browser applet.
    emit WebBrowserClosed(Service::AM::Frontend::WebExitReason::WindowClosed, "http://localhost/");
#endif
}

#ifdef YUZU_USE_QT_WEB_ENGINE
void MainWindow::WebBrowserShowPage(u64 session_id, const std::string& main_url,
                                    const std::string& additional_args, bool is_local) {
    if (session_id != web_applet_session_id || !web_applet || m_is_closing_window) {
        return;
    }

    if (web_applet_progress) {
        web_applet_progress->disconnect(this);
        web_applet_progress->close();
        web_applet_progress->deleteLater();
        web_applet_progress = nullptr;
    }
    if (web_applet_extract_watcher) {
        web_applet_extract_watcher->disconnect(this);
        web_applet_extract_watcher->deleteLater();
        web_applet_extract_watcher = nullptr;
    }

    if (is_local) {
        web_applet->LoadLocalWebPage(main_url, additional_args);
    } else {
        web_applet->LoadExternalWebPage(main_url, additional_args);
    }

    if (render_window->IsLoadingComplete()) {
        render_window->hide();
    }

    const auto& fb_layout = render_window->GetFramebufferLayout();
    const auto scale_ratio = devicePixelRatioF();
    web_applet->resize(fb_layout.screen.GetWidth() / scale_ratio,
                       fb_layout.screen.GetHeight() / scale_ratio);
    web_applet->move(fb_layout.screen.left / scale_ratio,
                     (fb_layout.screen.top / scale_ratio) + menuBar()->height());
    web_applet->setZoomFactor(static_cast<qreal>(fb_layout.screen.GetWidth() / scale_ratio) /
                              static_cast<qreal>(Layout::ScreenUndocked::Width));

    web_applet->setFocus();
    web_applet->show();

    // TODO (Morph): Remove this
    web_applet_exit_action = new QAction(tr("Disable Web Applet"), this);
    connect(web_applet_exit_action, &QAction::triggered, this, [this, session_id] {
        if (session_id != web_applet_session_id || !web_applet) {
            return;
        }
        const auto result = QMessageBox::warning(
            this, tr("Disable Web Applet"),
            tr("Disabling the web applet can lead to undefined behavior and should only be used "
               "with Super Mario 3D All-Stars. Are you sure you want to disable the web "
               "applet?\n(This can be re-enabled in the Debug settings.)"),
            QMessageBox::Yes | QMessageBox::No);
        if (result == QMessageBox::Yes && session_id == web_applet_session_id && web_applet) {
            Settings::values.disable_web_applet = true;
            web_applet->SetExitReason(Service::AM::Frontend::WebExitReason::EndButtonPressed);
            web_applet->SetFinished(true);
        }
    });
    ui->menubar->addAction(web_applet_exit_action);

    connect(web_applet, &QtNXWebEngineView::Finished, this,
            [this, session_id] { WebBrowserFinishSession(session_id); });
    connect(web_applet, &QWebEngineView::urlChanged, this,
            [this, session_id](const QUrl&) { WebBrowserPollState(session_id); });

    // A-11: event-driven 50ms check replaces 1ms processEvents() busy-wait and eliminates
    // stack use-after-free in async runJavaScript callbacks.
    web_applet_js_in_flight = false;
    web_applet_poll_timer = new QTimer(this);
    web_applet_poll_timer->setInterval(50);
    connect(web_applet_poll_timer, &QTimer::timeout, this,
            [this, session_id] { WebBrowserPollState(session_id); });
    web_applet_poll_timer->start();
}

void MainWindow::WebBrowserPollState(u64 session_id) {
    if (session_id != web_applet_session_id || !web_applet) {
        return;
    }

    if (web_applet->IsFinished()) {
        WebBrowserFinishSession(session_id);
        return;
    }

    const QString cur_url = web_applet->GetCurrentURL();
    if (cur_url.contains(QStringLiteral("localhost"))) {
        web_applet->SetLastURL(cur_url.toStdString());
        web_applet->SetExitReason(Service::AM::Frontend::WebExitReason::CallbackURL);
        web_applet->SetFinished(true);
        return;
    }

    if (!web_applet_js_in_flight && web_applet->page()) {
        web_applet_js_in_flight = true;
        QPointer<MainWindow> safe_this(this);
        web_applet->page()->runJavaScript(
            QStringLiteral("typeof end_applet !== 'undefined' && Boolean(end_applet);"),
            [safe_this, session_id](const QVariant& variant) {
                if (!safe_this || session_id != safe_this->web_applet_session_id ||
                    !safe_this->web_applet) {
                    return;
                }
                safe_this->web_applet_js_in_flight = false;
                if (variant.toBool()) {
                    safe_this->web_applet->SetExitReason(
                        Service::AM::Frontend::WebExitReason::EndButtonPressed);
                    safe_this->web_applet->SetFinished(true);
                }
            });
    }
}

void MainWindow::WebBrowserFinishSession(u64 session_id, bool emit_closed) {
    if (session_id != web_applet_session_id) {
        return;
    }
    ++web_applet_session_id;
    web_applet_js_in_flight = false;

    if (web_applet_poll_timer) {
        web_applet_poll_timer->stop();
        web_applet_poll_timer->deleteLater();
        web_applet_poll_timer = nullptr;
    }
    if (web_applet_progress) {
        web_applet_progress->disconnect(this);
        web_applet_progress->close();
        web_applet_progress->deleteLater();
        web_applet_progress = nullptr;
    }
    if (web_applet_extract_watcher) {
        auto* watcher = web_applet_extract_watcher;
        web_applet_extract_watcher = nullptr;
        watcher->disconnect(this);
        if (watcher->isFinished()) {
            watcher->deleteLater();
        } else {
            connect(watcher, &QFutureWatcher<void>::finished, watcher, &QObject::deleteLater);
        }
    }

    auto exit_reason = Service::AM::Frontend::WebExitReason::WindowClosed;
    std::string last_url = "http://localhost/";

    if (web_applet) {
        auto* applet = web_applet;
        web_applet = nullptr;
        applet->disconnect(this);
        exit_reason = applet->GetExitReason();
        last_url = applet->GetLastURL();
        applet->hide();
        applet->deleteLater();
    }

    if (web_applet_exit_action) {
        ui->menubar->removeAction(web_applet_exit_action);
        web_applet_exit_action->deleteLater();
        web_applet_exit_action = nullptr;
    }

    if (render_window) {
        render_window->setFocus();
        if (render_window->IsLoadingComplete()) {
            render_window->show();
        }
    }

    ui->action_Pause->setEnabled(true);
    ui->action_Restart->setEnabled(true);
    ui->action_Stop->setEnabled(true);

    if (emit_closed) {
        emit WebBrowserClosed(exit_reason, std::move(last_url));
    }
}
#endif

void MainWindow::WebBrowserRequestExit() {
#ifdef YUZU_USE_QT_WEB_ENGINE
    if (web_applet) {
        web_applet->SetExitReason(Service::AM::Frontend::WebExitReason::ExitRequested);
        web_applet->SetFinished(true);
        if (web_applet) {
            WebBrowserFinishSession(web_applet_session_id);
        }
    } else if (web_applet_extract_watcher || web_applet_progress) {
        WebBrowserFinishSession(web_applet_session_id);
    }
#endif
}


void MainWindow::InitializeDebugWidgets() {
    QMenu* debug_menu = ui->menu_View_Debugging;

    controller_dialog = new ControllerDialog(QtCommon::system->HIDCore(), input_subsystem, this);
    controller_dialog->hide();
    debug_menu->addAction(controller_dialog->toggleViewAction());
}

