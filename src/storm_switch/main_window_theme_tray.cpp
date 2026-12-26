// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "storm_switch/main_window_internal.h"
#include "storm_switch/common/storm_icons.h"
#ifdef _WIN32
#include <QWinEventNotifier>
#include "storm_switch/single_instance_win.h"
#endif

void MainWindow::SaveFooterSettings() {
    QStringList hidden;
    for (int i = 0; i < static_cast<int>(m_status_groups.size()); ++i) {
        if (m_status_groups[i] && m_status_groups[i]->property("stormUserHidden").toBool()) {
            hidden.append(QStringLiteral("grp_%1").arg(i));
        }
    }
    const std::vector<std::pair<QString, QWidget*>> btns = {
        {QStringLiteral("refresh"), refresh_button},
        {QStringLiteral("addons"), addons_status_button},
        {QStringLiteral("fullscreen"), fullscreen_button},
        {QStringLiteral("renderer"), renderer_status_button},
        {QStringLiteral("gpu_acc"), gpu_accuracy_button},
        {QStringLiteral("cpu_acc"), cpu_accuracy_button},
        {QStringLiteral("vsync"), vsync_mode_button},
        {QStringLiteral("dma"), dma_accuracy_button},
        {QStringLiteral("gpu_fence"), gpu_fence_button},
        {QStringLiteral("nvdec"), nvdec_status_button},
        {QStringLiteral("aa"), aa_status_button},
        {QStringLiteral("filter"), filter_status_button},
        {QStringLiteral("shader"), shader_status_button},
        {QStringLiteral("aspect"), aspect_ratio_button},
        {QStringLiteral("res_scale"), res_scale_button},
        {QStringLiteral("vram"), vram_mode_button},
        {QStringLiteral("anisotropy"), anisotropy_button},
        {QStringLiteral("disk_cache"), disk_cache_button},
        {QStringLiteral("astc_decode"), astc_decode_button},
        {QStringLiteral("astc_recompress"), astc_recompress_button},
        {QStringLiteral("dock"), dock_status_button},
        {QStringLiteral("airplane"), airplane_mode_button},
        {QStringLiteral("speed_limit"), speed_limit_button},
        {QStringLiteral("volume"), volume_button},
        {QStringLiteral("mute"), mute_button},
        {QStringLiteral("firmware"), firmware_label},
    };
    for (const auto& [id, w] : btns) {
        if (w && w->property("stormUserHidden").toBool()) {
            hidden.append(id);
        }
    }
    UISettings::values.hidden_footer_items.SetValue(hidden.join(QLatin1Char(';')).toStdString());
}

void MainWindow::LoadFooterSettings() {
    const std::vector<std::pair<QString, QWidget*>> btns = {
        {QStringLiteral("refresh"), refresh_button},
        {QStringLiteral("addons"), addons_status_button},
        {QStringLiteral("fullscreen"), fullscreen_button},
        {QStringLiteral("renderer"), renderer_status_button},
        {QStringLiteral("gpu_acc"), gpu_accuracy_button},
        {QStringLiteral("cpu_acc"), cpu_accuracy_button},
        {QStringLiteral("vsync"), vsync_mode_button},
        {QStringLiteral("dma"), dma_accuracy_button},
        {QStringLiteral("gpu_fence"), gpu_fence_button},
        {QStringLiteral("nvdec"), nvdec_status_button},
        {QStringLiteral("aa"), aa_status_button},
        {QStringLiteral("filter"), filter_status_button},
        {QStringLiteral("shader"), shader_status_button},
        {QStringLiteral("aspect"), aspect_ratio_button},
        {QStringLiteral("res_scale"), res_scale_button},
        {QStringLiteral("vram"), vram_mode_button},
        {QStringLiteral("anisotropy"), anisotropy_button},
        {QStringLiteral("disk_cache"), disk_cache_button},
        {QStringLiteral("astc_decode"), astc_decode_button},
        {QStringLiteral("astc_recompress"), astc_recompress_button},
        {QStringLiteral("dock"), dock_status_button},
        {QStringLiteral("airplane"), airplane_mode_button},
        {QStringLiteral("speed_limit"), speed_limit_button},
        {QStringLiteral("volume"), volume_button},
        {QStringLiteral("mute"), mute_button},
        {QStringLiteral("firmware"), firmware_label},
    };

    const std::string saved = UISettings::values.hidden_footer_items.GetValue();
    QStringList hidden = QString::fromStdString(saved).split(QLatin1Char(';'), Qt::SkipEmptyParts);

    static const std::string kPrevDefault =
        "grp_4;cpu_acc;dma;gpu_fence;nvdec;aa;shader;aspect;vram;anisotropy;disk_cache;astc_decode;astc_recompress;mute";
    if (saved.empty() || saved == kPrevDefault || hidden.size() >= 22) {
        // Ultra-clean compact default: 10 essential daily pills, every other setting 1 click away via group headers & gear
        const std::string compact_default =
            "grp_4;fullscreen;cpu_acc;vsync;dma;gpu_fence;nvdec;aa;shader;aspect;vram;anisotropy;disk_cache;astc_decode;astc_recompress;airplane;mute";
        UISettings::values.hidden_footer_items.SetValue(compact_default);
        hidden = QString::fromStdString(compact_default).split(QLatin1Char(';'), Qt::SkipEmptyParts);
    }

    for (int i = 0; i < static_cast<int>(m_status_groups.size()); ++i) {
        if (!m_status_groups[i]) {
            continue;
        }
        const bool user_hidden = hidden.contains(QStringLiteral("grp_%1").arg(i));
        m_status_groups[i]->setProperty("stormUserHidden", user_hidden);
        m_status_groups[i]->setVisible(!user_hidden);
    }

    for (const auto& [id, w] : btns) {
        if (!w) {
            continue;
        }
        const bool user_hidden = hidden.contains(id);
        w->setProperty("stormUserHidden", user_hidden);
        if (w == refresh_button && emulation_running) {
            w->setVisible(false);
        } else if (w == firmware_label && firmware_label->text().isEmpty()) {
            w->setVisible(false);
        } else {
            w->setVisible(!user_hidden);
        }
    }
    UpdateStatusBarResponsiveVisibility();
}

void MainWindow::ShowMenuAtWidget(QMenu& menu, QWidget* widget) {
    if (!widget) {
        menu.exec(QCursor::pos());
        return;
    }
    menu.ensurePolished();
    const QSize menu_size = menu.sizeHint();
    const QPoint global_pos = widget->mapToGlobal(QPoint(0, 0));
    int x = global_pos.x();
    int y = global_pos.y() - menu_size.height();

    const auto* screen = widget->screen();
    if (screen) {
        const QRect screen_geo = screen->availableGeometry();
        if (y < screen_geo.top()) {
            y = global_pos.y() + widget->height();
        }
        if (x + menu_size.width() > screen_geo.right()) {
            x = screen_geo.right() - menu_size.width();
        }
        if (x < screen_geo.left()) {
            x = screen_geo.left();
        }
    }
    menu.exec(QPoint(x, y));
}


void MainWindow::UpdateStatusButtons() {
    if (renderer_status_button) {
        renderer_status_button->setChecked(Settings::values.renderer_backend.GetValue() ==
                                           Settings::RendererBackend::Vulkan);
    }
    UpdateAPIText();
    UpdateGPUAccuracyButton();
    UpdateDockedButton();
    UpdateFilterText();
    UpdateAAText();
    UpdateAspectText();
    UpdateDmaText();
    UpdateGpuFenceText();
    UpdateVramText();
    UpdateAnisotropyText();
    UpdateAstcDecodeText();
    UpdateAstcRecompressText();
    UpdateResScaleText();
    UpdateAirplaneModeButton();
    UpdateVSyncText();
    UpdateSpeedLimitText();
    UpdateNvdecText();
    UpdateCpuAccuracyText();
    UpdateDiskCacheText();
    UpdateFullscreenButton();
    UpdateRefreshButton();
    UpdateMuteButton();
    UpdateVolumeUI();
    UpdateGameFixStatusButton();
    if (firmware_label) {
        firmware_label->setIcon(StormIcons::Get(StormIcons::IconId::Firmware, 15));
        StormDesign::EnsureButtonTextFit(firmware_label);
    }
    if (multiplayer_state && multiplayer_state->GetStatusButton()) {
        StormDesign::EnsureButtonTextFit(multiplayer_state->GetStatusButton());
    }
    UpdateStatusBarResponsiveVisibility();
}

// TODO(crueter): Use this for game list stuff
void MainWindow::UpdateUISettings() {
    if (!ui->action_Fullscreen->isChecked()) {
        UISettings::values.geometry = saveGeometry();
        UISettings::values.renderwindow_geometry = render_window->saveGeometry();
    }
    UISettings::values.state = saveState();
    UISettings::values.single_window_mode = ui->action_Single_Window_Mode->isChecked();
    UISettings::values.fullscreen = ui->action_Fullscreen->isChecked();
    UISettings::values.show_filter_bar = ui->action_Show_Filter_Bar->isChecked();
    UISettings::values.show_status_bar = ui->action_Show_Status_Bar->isChecked();
    UISettings::values.show_perf_overlay = ui->action_Show_Performance_Overlay->isChecked();

    UISettings::values.first_start = false;

    Settings::values.enable_overlay = ui->action_Enable_Overlay_Applet->isChecked();
}

void MainWindow::UpdateInputDrivers() {
    const bool is_hidden = isHidden() || isMinimized();
    if (!emulation_running && is_hidden) {
        update_input_timer.stop();
        return;
    }
    const bool high_rate = emulation_running || (controller_dialog && controller_dialog->isVisible());
    const int desired_interval = high_rate ? 4 : 150;
    const Qt::TimerType desired_type = high_rate ? Qt::PreciseTimer : Qt::CoarseTimer;
    if (update_input_timer.timerType() != desired_type) {
        update_input_timer.setTimerType(desired_type);
    }
    if (update_input_timer.interval() != desired_interval) {
        update_input_timer.setInterval(desired_interval);
    }
    if (!input_subsystem)
        return;
    input_subsystem->PumpEvents();
}

void MainWindow::InitializeSystemTray() {
    if (m_tray_icon || !QSystemTrayIcon::isSystemTrayAvailable()) {
        return;
    }

    m_tray_icon = new QSystemTrayIcon(windowIcon(), this);
    m_tray_icon->setToolTip(QStringLiteral("STORM SWITCH"));

    m_tray_menu = new QMenu(this);
    m_tray_menu->setObjectName(QStringLiteral("StormSystemTrayMenu"));
    m_tray_menu->setFont(QFont(StormDesign::ResolveActiveUiFontFamily(), 9));
    // A-10: QMenu#StormSystemTrayMenu is styled globally by UpdateUITheme().

    // First item: unclickable info header (Law 1: zero icons/emojis, Segoe UI 9pt)
    const QString init_ready = StormLangStorm11(
        QStringLiteral("Готов к работе"), QStringLiteral("Ready"), QStringLiteral("Bereit"),
        QStringLiteral("Prêt"), QStringLiteral("就绪"), QStringLiteral("준비 완료"),
        QStringLiteral("準備完了"), QStringLiteral("Listo"), QStringLiteral("Pronto"),
        QStringLiteral("Pronto"), QStringLiteral("तैयार"));
    m_tray_header_action = m_tray_menu->addAction(QStringLiteral("STORM SWITCH - %1").arg(init_ready));

    m_tray_header_action->setEnabled(false);

    m_tray_header_action->setIconVisibleInMenu(false);


    m_tray_menu->addSeparator();


    // 1. Restore (Bold Segoe UI 9pt)
    m_tray_restore_action = m_tray_menu->addAction(StormLang(
        QStringLiteral("Развернуть STORM SWITCH"), QStringLiteral("Restore STORM SWITCH")));
    QFont bold_font(QStringLiteral("Segoe UI"), 9, QFont::Bold);
    m_tray_restore_action->setFont(bold_font);
    m_tray_restore_action->setIconVisibleInMenu(false);

    // 2. Pause / Resume
    m_tray_pause_action = m_tray_menu->addAction(StormLang(
        QStringLiteral("Пауза / Продолжить эмуляцию"), QStringLiteral("Pause / Resume Emulation")));
    m_tray_pause_action->setIconVisibleInMenu(false);

    // 3. Settings...
    m_tray_settings_action = m_tray_menu->addAction(StormLang(
        QStringLiteral("Параметры..."), QStringLiteral("Configure...")));
    m_tray_settings_action->setIconVisibleInMenu(false);

    // 4. About
    m_tray_about_action = m_tray_menu->addAction(StormLang(
        QStringLiteral("О программе"), QStringLiteral("About")));
    m_tray_about_action->setIconVisibleInMenu(false);
    connect(m_tray_about_action, &QAction::triggered, this, &MainWindow::OnAbout);

    m_tray_menu->addSeparator();

    // 5. Exit
    m_tray_exit_action = m_tray_menu->addAction(StormLang(
        QStringLiteral("Выход"), QStringLiteral("Exit")));
    m_tray_exit_action->setIconVisibleInMenu(false);

    connect(m_tray_restore_action, &QAction::triggered, this, [this]() {
        RestoreAndActivateWindow();
    });

    connect(m_tray_pause_action, &QAction::triggered, this, [this]() {
        OnPauseContinueGame();
    });

    connect(m_tray_settings_action, &QAction::triggered, this, [this]() {
        RestoreAndActivateWindow();
        OnConfigure();
    });

    connect(m_tray_exit_action, &QAction::triggered, this, [this]() {
        if (m_tray_icon) {
            m_tray_icon->hide();
        }
        close();
    });

    connect(m_tray_icon, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) {
        if (reason == QSystemTrayIcon::Trigger || reason == QSystemTrayIcon::DoubleClick) {
            RestoreAndActivateWindow();
        }
    });

    m_tray_icon->setContextMenu(m_tray_menu);
    UpdateSystemTrayStrings();
    m_tray_icon->show();
}

void MainWindow::InitializeSingleInstanceListener() {
#ifdef _WIN32
    StormWin::InitPrimaryInstanceIpc();
    HWND hwnd = reinterpret_cast<HWND>(winId());
    StormWin::UpdatePrimaryInstanceHwnd(hwnd);

    m_wm_restore = RegisterWindowMessageW(StormWin::GetRestoreWindowMessageName().c_str());
    typedef BOOL(WINAPI* PFN_ChangeWindowMessageFilterEx)(HWND, UINT, DWORD, PCHANGEFILTERSTRUCT);
    if (m_wm_restore != 0) {
        if (HMODULE user32 = GetModuleHandleW(L"user32.dll")) {
            auto pfnFilterEx = reinterpret_cast<PFN_ChangeWindowMessageFilterEx>(
                GetProcAddress(user32, "ChangeWindowMessageFilterEx"));
            if (pfnFilterEx) {
                pfnFilterEx(hwnd, m_wm_restore, 1 /* MSGFLT_ALLOW */, nullptr);
            }
        }
    }

    HANDLE restore_event = StormWin::GetPrimaryRestoreEventHandle();
    if (!m_restore_notifier && restore_event) {
        m_restore_notifier = new QWinEventNotifier(restore_event, this);
        connect(m_restore_notifier, &QWinEventNotifier::activated, this, [this](Qt::HANDLE) {
            RestoreAndActivateWindow();
        });
    }
#endif
}

void MainWindow::ShutdownSingleInstanceListener() {
#ifdef _WIN32
    if (m_restore_notifier) {
        m_restore_notifier->setEnabled(false);
        delete m_restore_notifier;
        m_restore_notifier = nullptr;
    }
    StormWin::UpdatePrimaryInstanceHwnd(nullptr);
#endif
}

void MainWindow::RestoreAndActivateWindow() {
    if (m_is_closing_window) {
        return;
    }

    const Qt::WindowStates cur_state = windowState();
    const bool was_fullscreen = (cur_state & Qt::WindowFullScreen) != 0;
    const bool was_maximized = (cur_state & Qt::WindowMaximized) != 0;

    if (was_fullscreen) {
        setWindowState((cur_state & ~Qt::WindowMinimized) | Qt::WindowActive);
        showFullScreen();
    } else if (was_maximized) {
        setWindowState((cur_state & ~Qt::WindowMinimized) | Qt::WindowActive);
        showMaximized();
    } else {
        setWindowState((cur_state & ~Qt::WindowMinimized) | Qt::WindowActive);
        show();
        showNormal();
    }

#ifdef _WIN32
    HWND hwnd = reinterpret_cast<HWND>(winId());
    StormWin::UpdatePrimaryInstanceHwnd(hwnd);
    if (IsIconic(hwnd)) {
        ShowWindow(hwnd, SW_RESTORE);
    } else if (!IsWindowVisible(hwnd)) {
        ShowWindow(hwnd, SW_SHOW);
    }
#endif

    if (render_window && render_window->isWindow() && render_window->parent() == nullptr &&
        emulation_running) {
        render_window->setWindowState(
            (render_window->windowState() & ~Qt::WindowMinimized) | Qt::WindowActive);
        render_window->show();
        render_window->raise();
        render_window->activateWindow();
    }

#ifdef _WIN32
    StormWin::ForceWindowToForeground(hwnd);
    StormWin::SignalRestoreAck();
#endif

    raise();
    activateWindow();
}

void MainWindow::UpdateSystemTrayStrings() {
    if (!m_tray_menu) {
        return;
    }

    if (m_tray_header_action) {
        const QString ready_str = StormLangStorm11(
            QStringLiteral("Готов к работе"), QStringLiteral("Ready"), QStringLiteral("Bereit"),
            QStringLiteral("Prêt"), QStringLiteral("就绪"), QStringLiteral("준비 완료"),
            QStringLiteral("準備完了"), QStringLiteral("Listo"), QStringLiteral("Pronto"),
            QStringLiteral("Pronto"), QStringLiteral("तैयार"));
        m_tray_header_action->setText(QStringLiteral("STORM SWITCH - %1").arg(ready_str));
    }

    if (m_tray_restore_action) {
        m_tray_restore_action->setText(StormLangStorm11(
            QStringLiteral("Развернуть STORM SWITCH"),
            QStringLiteral("Restore STORM SWITCH"),
            QStringLiteral("STORM SWITCH wiederherstellen"),
            QStringLiteral("Restaurer STORM SWITCH"),
            QStringLiteral("展开 STORM SWITCH"),
            QStringLiteral("STORM SWITCH 열기"),
            QStringLiteral("STORM SWITCH を表示"),
            QStringLiteral("Restaurar STORM SWITCH"),
            QStringLiteral("Ripristina STORM SWITCH"),
            QStringLiteral("Restaurar STORM SWITCH"),
            QStringLiteral("STORM SWITCH पुनर्स्थापित करें")
        ));
    }

    if (m_tray_pause_action) {
        m_tray_pause_action->setText(StormLangStorm11(
            QStringLiteral("Пауза / Продолжить эмуляцию"),
            QStringLiteral("Pause / Resume Emulation"),
            QStringLiteral("Pause / Emulation fortsetzen"),
            QStringLiteral("Pause / Reprendre l'émulation"),
            QStringLiteral("暂停 / 继续模拟"),
            QStringLiteral("일시 정지 / 에뮬레이션 재개"),
            QStringLiteral("一時停止 / エミュレーション再開"),
            QStringLiteral("Pausar / Continuar emulación"),
            QStringLiteral("Pausa / Riprendi emulazione"),
            QStringLiteral("Pausar / Retomar emulação"),
            QStringLiteral("रोकें / अनुकरण फिर से शुरू करें")
        ));
    }

    if (m_tray_settings_action) {
        m_tray_settings_action->setText(StormLangStorm11(
            QStringLiteral("Настройки..."),
            QStringLiteral("Settings..."),
            QStringLiteral("Einstellungen..."),
            QStringLiteral("Paramètres..."),
            QStringLiteral("设置..."),
            QStringLiteral("설정..."),
            QStringLiteral("設定..."),
            QStringLiteral("Ajustes..."),
            QStringLiteral("Impostazioni..."),
            QStringLiteral("Configurações..."),
            QStringLiteral("सेटिंग्स...")
        ));
    }

    if (m_tray_about_action) {
        m_tray_about_action->setText(StormLangStorm11(
            QStringLiteral("О программе"),
            QStringLiteral("About"),
            QStringLiteral("Über das Programm"),
            QStringLiteral("À propos"),
            QStringLiteral("关于程序"),
            QStringLiteral("정보"),
            QStringLiteral("バージョン情報"),
            QStringLiteral("Acerca de"),
            QStringLiteral("Informazioni"),
            QStringLiteral("Sobre"),
            QStringLiteral("के बारे में")
        ));
    }

    if (m_tray_exit_action) {
        m_tray_exit_action->setText(StormLangStorm11(
            QStringLiteral("Выход"),
            QStringLiteral("Exit"),
            QStringLiteral("Beenden"),
            QStringLiteral("Quitter"),
            QStringLiteral("退出"),
            QStringLiteral("종료"),
            QStringLiteral("終了"),
            QStringLiteral("Salir"),
            QStringLiteral("Esci"),
            QStringLiteral("Sair"),
            QStringLiteral("बाहर निकलें")
        ));
    }
}

void MainWindow::HideMouseCursor() {
    if (!render_window) {
        return;
    }
    if (QtCommon::emu_thread == nullptr && UISettings::values.hide_mouse) {
        mouse_hide_timer.stop();
        ShowMouseCursor();
        return;
    }
    if (QApplication::activePopupWidget() != nullptr ||
        QApplication::activeModalWidget() != nullptr || !render_window->isActiveWindow()) {
        ShowMouseCursor();
        return;
    }
    render_window->SetCursorHidden(true);
}

void MainWindow::ShowMouseCursor() {
    if (!render_window) {
        return;
    }
    if (render_window->IsMouseCaptured()) {
        render_window->SetMouseCaptured(false);
    } else {
        render_window->SetCursorHidden(false);
    }
    if (QtCommon::emu_thread != nullptr && UISettings::values.hide_mouse && isFullScreen() &&
        !Settings::IsAnyMouseModeActive()) {
        mouse_hide_timer.start();
    }
}

void MainWindow::OnMouseActivity() {
    if (!render_window) {
        return;
    }
    const bool is_running =
        emulation_running && QtCommon::emu_thread != nullptr && QtCommon::emu_thread->IsRunning();
    const bool has_overlay_ui =
        QApplication::activePopupWidget() != nullptr || QApplication::activeModalWidget() != nullptr;
    if (is_running && !has_overlay_ui && render_window->isActiveWindow() &&
        Settings::IsAnyMouseModeActive() && render_window->IsMouseCaptured()) {
        mouse_hide_timer.stop();
        render_window->SetCursorHidden(true);
        return;
    }
    ShowMouseCursor();
}

void MainWindow::SetMouseCaptureState(bool active, bool show_osd) {
    if (!render_window) {
        return;
    }
    const bool is_running =
        emulation_running && QtCommon::emu_thread != nullptr && QtCommon::emu_thread->IsRunning();
    const bool has_overlay_ui =
        QApplication::activePopupWidget() != nullptr || QApplication::activeModalWidget() != nullptr;

    if (!active || !is_running || has_overlay_ui || !render_window->isActiveWindow() ||
        !Settings::IsAnyMouseModeActive()) {
        const bool was_captured = render_window->IsMouseCaptured();
        mouse_hide_timer.stop();
        render_window->SetMouseCaptured(false);
        render_window->SetHoverEnabled(false);
        ShowMouseCursor();
        if (!active && was_captured && show_osd && in_game_notification && is_running) {
            const QString osd_title = StormLang(
                QStringLiteral("Управление мышью"), QStringLiteral("Mouse Control"),
                QStringLiteral("Maussteuerung"), QStringLiteral("Contrôle souris"),
                QStringLiteral("鼠标控制"), QStringLiteral("マウス操作"));
            const QString osd_msg = StormLang(
                QStringLiteral("Мышь отпущена (Ctrl+F9 / клик - захватить)"),
                QStringLiteral("Mouse released (Ctrl+F9 / click to capture)"),
                QStringLiteral("Maus freigegeben (Strg+F9 / Klick zum Erfassen)"),
                QStringLiteral("Souris libérée (Ctrl+F9 / clic pour capturer)"),
                QStringLiteral("已释放鼠标 (Ctrl+F9 / 点击以捕获)"),
                QStringLiteral("マウスを解放しました (Ctrl+F9 / クリックで再キャプチャ)"));
            in_game_notification->ShowNotification(osd_title, osd_msg, QColor(245, 158, 11),
                                                   QStringLiteral("🖱️"), 2200);
        }
        return;
    }

    mouse_hide_timer.stop();
    render_window->SetHoverEnabled(true);
    render_window->SetMouseCaptured(true);
    HideMouseCursor();

    if (show_osd && in_game_notification) {
        const QString osd_title = StormLang(
            QStringLiteral("Управление мышью"), QStringLiteral("Mouse Control"),
            QStringLiteral("Maussteuerung"), QStringLiteral("Contrôle souris"),
            QStringLiteral("鼠标控制"), QStringLiteral("マウス操作"));
        const QString osd_msg = StormLang(
            QStringLiteral("Мышь захвачена (Esc / Ctrl+F9 - отпустить)"),
            QStringLiteral("Mouse captured (Esc / Ctrl+F9 to release)"),
            QStringLiteral("Maus erfasst (Esc / Strg+F9 zum Freigeben)"),
            QStringLiteral("Souris capturée (Échap / Ctrl+F9 pour libérer)"),
            QStringLiteral("已捕获鼠标 (Esc / Ctrl+F9 释放)"),
            QStringLiteral("マウスをキャプチャ中 (Esc / Ctrl+F9 で解放)"));
        in_game_notification->ShowNotification(osd_title, osd_msg, QColor(0, 229, 255),
                                               QStringLiteral("🖱️"), 2600);
    }
}

void MainWindow::OnCheckFirmwareDecryption() {
    if (!ContentManager::AreKeysPresent()) {
        QMessageBox msg(this);
        msg.setWindowTitle(StormLang(
            QStringLiteral("Отсутствуют ключи дешифрования"),
            QStringLiteral("Decryption Keys Missing"),
            QStringLiteral("Entschlüsselungsschlüssel fehlen"),
            QStringLiteral("Clés de déchiffrement manquantes"),
            QStringLiteral("缺少解密密钥"),
            QStringLiteral("復号キーがありません")
        ));
        msg.setText(StormLang(
            QStringLiteral("Ключи шифрования (prod.keys) не найдены.\nЖелаете загрузить и установить актуальные ключи онлайн?"),
            QStringLiteral("Decryption keys (prod.keys) not found.\nWould you like to download and install the latest keys online?"),
            QStringLiteral("Entschlüsselungsschlüssel (prod.keys) nicht gefunden.\nMöchten Sie die neuesten Schlüssel online herunterladen und installieren?"),
            QStringLiteral("Clés de déchiffrement (prod.keys) introuvables.\nSouhaitez-vous télécharger et installer les clés actuelles en ligne ?"),
            QStringLiteral("未找到加密密钥 (prod.keys)。\n是否要在线下载并安装最新的密钥？"),
            QStringLiteral("暗号化キー (prod.keys) が見つかりません。\nオンラインで最新のキーをダウンロードしてインストールしますか？")
        ));
        msg.setIcon(QMessageBox::Question);
        auto* online_btn = msg.addButton(StormLang(
            QStringLiteral("🌐 Установить онлайн"),
            QStringLiteral("🌐 Install Online"),
            QStringLiteral("🌐 Online installieren"),
            QStringLiteral("🌐 Installer en ligne"),
            QStringLiteral("🌐 在线安装"),
            QStringLiteral("🌐 オンラインでインストール")
        ), QMessageBox::ActionRole);
        auto* file_btn = msg.addButton(StormLang(
            QStringLiteral("Выбрать файл"),
            QStringLiteral("Select File"),
            QStringLiteral("Datei auswählen"),
            QStringLiteral("Choisir un fichier"),
            QStringLiteral("选择文件"),
            QStringLiteral("ファイルを選択")
        ), QMessageBox::ActionRole);
        msg.addButton(StormLang(
            QStringLiteral("Позже"),
            QStringLiteral("Later"),
            QStringLiteral("Später"),
            QStringLiteral("Plus tard"),
            QStringLiteral("稍后"),
            QStringLiteral("後で")
        ), QMessageBox::RejectRole);
        msg.exec();

        if (msg.clickedButton() == online_btn) {
            OnInstallKeysOnline();
        } else if (msg.clickedButton() == file_btn) {
            OnInstallDecryptionKeys();
        }
    }

    QTimer::singleShot(150, this, &MainWindow::SetFirmwareVersion);
    UpdateMenuState();
}


#ifdef __unix__
void MainWindow::OnCheckGraphicsBackend() {
    const QString platformName = QGuiApplication::platformName();
    const QByteArray qtPlatform = qgetenv("QT_QPA_PLATFORM");

    if (platformName == QStringLiteral("xcb") || qtPlatform == "xcb")
        return;

    const bool isWayland =
        platformName.startsWith(QStringLiteral("wayland"), Qt::CaseInsensitive) ||
        qtPlatform.startsWith("wayland");
    if (!isWayland)
        return;

    const bool currently_hidden = UISettings::values.gui_hide_backend_warning.GetValue();
    if (currently_hidden)
        return;

    QMessageBox msgbox(this);
    msgbox.setWindowTitle(tr("Wayland Detected!"));
    msgbox.setText(
        tr("Wayland is known to have significant performance issues and mysterious bugs.\n"
           "It's recommended to use X11 instead.\n\n"
           "Would you like to force it for future launches?"));
    msgbox.setIcon(QMessageBox::Warning);

    QPushButton* okButton = msgbox.addButton(tr("Use X11"), QMessageBox::AcceptRole);
    msgbox.addButton(tr("Continue with Wayland"), QMessageBox::RejectRole);
    msgbox.setDefaultButton(okButton);

    QCheckBox* cb = new QCheckBox(tr("Don't show again"), &msgbox);
    cb->setChecked(currently_hidden);
    msgbox.setCheckBox(cb);

    msgbox.exec();

    const bool hide = cb->isChecked();
    if (hide != currently_hidden) {
        UISettings::values.gui_hide_backend_warning.SetValue(hide);
    }

    if (msgbox.clickedButton() == okButton) {
        UISettings::values.gui_force_x11.SetValue(true);
        GraphicsBackend::SetForceX11(true);
        QMessageBox::information(this, tr("Restart Required"),
                                 tr("Restart STORM SWITCH to apply the X11 backend."));
    }
}
#endif

bool MainWindow::CheckFirmwarePresence() {
    return FirmwareManager::CheckFirmwarePresence(*QtCommon::system.get());
}

void MainWindow::SetFirmwareVersion() {
    const auto pair = FirmwareManager::GetFirmwareVersion(*QtCommon::system.get());
    const auto firmware_data = pair.first;
    const auto result = pair.second;

    if (result.IsError() || !CheckFirmwarePresence()) {
        LOG_INFO(Frontend, "Installed firmware: No firmware available");
        ui->menu_Applets->setEnabled(false);
        ui->menu_Create_Shortcuts->setEnabled(false);
        firmware_label->setIcon(StormIcons::Get(StormIcons::IconId::Firmware, 15));
        firmware_label->setText(StormLang(
            QStringLiteral("FW: Нет"),
            QStringLiteral("FW: None"),
            QStringLiteral("FW: Keine"),
            QStringLiteral("FW : Aucun"),
            QStringLiteral("固件: 无"),
            QStringLiteral("FW: なし")
        ));
        StormDesign::ApplyDynamicProperty(firmware_label, "stormStatusState",
                                          QStringLiteral("missing"));
        firmware_label->setToolTip(StormLang(
            QStringLiteral("Прошивка не установлена (Инструменты -> Установить прошивку)"),
            QStringLiteral("Firmware not installed (Tools -> Install firmware)"),
            QStringLiteral("Firmware nicht installiert (Werkzeuge -> Firmware installieren)"),
            QStringLiteral("Firmware non installé (Outils -> Installer le firmware)"),
            QStringLiteral("固件未安装 (工具 -> 安装固件)"),
            QStringLiteral("ファームウェアがインストールされていません (ツール -> ファームウェアのインストール)")
        ));
        StormDesign::EnsureButtonTextFit(firmware_label);
        firmware_label->setVisible(!firmware_label->property("stormUserHidden").toBool());
        ScheduleStatusBarResponsiveUpdate();
        return;
    }

    firmware_label->setVisible(!firmware_label->property("stormUserHidden").toBool());
    ui->menu_Applets->setEnabled(true);
    ui->menu_Create_Shortcuts->setEnabled(true);

    const std::string display_version(firmware_data.display_version.data());
    const std::string display_title(firmware_data.display_title.data());

    static std::string s_last_logged_fw;
    if (s_last_logged_fw != display_version) {
        s_last_logged_fw = display_version;
        LOG_INFO(Frontend, "Installed firmware: {}", display_version);
    }

    firmware_label->setIcon(StormIcons::Get(StormIcons::IconId::Firmware, 15));
    firmware_label->setText(QStringLiteral("FW %1").arg(QString::fromStdString(display_version)));
    StormDesign::ApplyDynamicProperty(firmware_label, "stormStatusState", QString{});
    firmware_label->setToolTip(QString::fromStdString(display_title));
    StormDesign::EnsureButtonTextFit(firmware_label);
    ScheduleStatusBarResponsiveUpdate();
}

void MainWindow::SetFPSSuffix() {
    switch (Settings::values.current_speed_mode.GetValue()) {
    case Settings::SpeedMode::Slow:
        m_fpsSuffix = tr("Slow");
        break;
    case Settings::SpeedMode::Turbo:
        m_fpsSuffix = tr("Turbo");
        break;
    case Settings::SpeedMode::Standard:
        const bool limited = Settings::values.use_speed_limit.GetValue();
        m_fpsSuffix = limited ? QString{} : tr("Unlocked");
        break;
    }
}

bool MainWindow::SelectRomFSDumpTarget(const FileSys::ContentProvider& installed, u64 program_id,
                                       u64* selected_title_id, u8* selected_content_record_type) {
    using ContentInfo = std::tuple<u64, FileSys::TitleType, FileSys::ContentRecordType>;
    boost::container::flat_set<ContentInfo> available_title_ids;

    const auto RetrieveEntries = [&](FileSys::TitleType title_type,
                                     FileSys::ContentRecordType record_type) {
        const auto entries = installed.ListEntriesFilter(title_type, record_type);
        for (const auto& entry : entries) {
            if (FileSys::GetBaseTitleID(entry.title_id) == program_id &&
                installed.GetEntry(entry)->GetStatus() == Loader::ResultStatus::Success) {
                available_title_ids.insert({entry.title_id, title_type, record_type});
            }
        }
    };

    RetrieveEntries(FileSys::TitleType::Application, FileSys::ContentRecordType::Program);
    RetrieveEntries(FileSys::TitleType::Application, FileSys::ContentRecordType::HtmlDocument);
    RetrieveEntries(FileSys::TitleType::Application, FileSys::ContentRecordType::LegalInformation);
    RetrieveEntries(FileSys::TitleType::AOC, FileSys::ContentRecordType::Data);

    if (available_title_ids.empty()) {
        return false;
    }

    size_t title_index = 0;

    if (available_title_ids.size() > 1) {
        QStringList list;
        for (auto& [title_id, title_type, record_type] : available_title_ids) {
            const auto hex_title_id = QString::fromStdString(fmt::format("{:X}", title_id));
            if (record_type == FileSys::ContentRecordType::Program) {
                list.push_back(QStringLiteral("Program [%1]").arg(hex_title_id));
            } else if (record_type == FileSys::ContentRecordType::HtmlDocument) {
                list.push_back(QStringLiteral("HTML document [%1]").arg(hex_title_id));
            } else if (record_type == FileSys::ContentRecordType::LegalInformation) {
                list.push_back(QStringLiteral("Legal information [%1]").arg(hex_title_id));
            } else {
                list.push_back(
                    QStringLiteral("DLC %1 [%2]").arg(title_id & 0x7FF).arg(hex_title_id));
            }
        }

        bool ok;
        const auto res = QInputDialog::getItem(
            this, tr("Select RomFS Dump Target"),
            tr("Please select which RomFS you would like to dump."), list, 0, false, &ok);
        if (!ok) {
            return false;
        }

        title_index = list.indexOf(res);
    }

    const auto& [title_id, title_type, record_type] = *available_title_ids.nth(title_index);
    *selected_title_id = title_id;
    *selected_content_record_type = static_cast<u8>(record_type);
    return true;
}

bool MainWindow::ConfirmClose() {
    if (QtCommon::emu_thread == nullptr ||
        UISettings::values.confirm_before_stopping.GetValue() == ConfirmStop::Ask_Never)
        return true;

    if (!QtCommon::system->GetExitLocked() &&
        UISettings::values.confirm_before_stopping.GetValue() == ConfirmStop::Ask_Based_On_Game)
        return true;

    const auto text = StormLang(
        QStringLiteral("Вы действительно хотите закрыть STORM SWITCH?"),
        QStringLiteral("Are you sure you want to close STORM SWITCH?"),
        QStringLiteral("Möchten Sie STORM SWITCH wirklich schließen?"),
        QStringLiteral("Voulez-vous vraiment fermer STORM SWITCH ?"),
        QStringLiteral("您确定要关闭 STORM SWITCH 吗？"),
        QStringLiteral("STORM SWITCH を本当に終了しますか？")
    );
    return question(this, QStringLiteral("STORM SWITCH"), text);
}

#ifdef _WIN32
bool MainWindow::nativeEvent(const QByteArray& eventType, void* message, qintptr* result) {
    if (message != nullptr) {
        const auto* msg = static_cast<const MSG*>(message);
        if (m_wm_restore != 0 && msg->message == m_wm_restore) {
            QMetaObject::invokeMethod(
                this, [this]() { RestoreAndActivateWindow(); }, Qt::QueuedConnection);
            if (result != nullptr) {
                *result = 1;
            }
            return true;
        }
        // Hot-plug refresh when MicroSD / USB flash drives are inserted or removed
        if (msg->message == WM_DEVICECHANGE &&
            (msg->wParam == 0x8000 /* DBT_DEVICEARRIVAL */ ||
             msg->wParam == 0x8004 /* DBT_DEVICEREMOVECOMPLETE */)) {
            if (!m_is_closing_window && game_list != nullptr) {
                game_list->SchedulePopulateAsync(700);
            }
        }
        if (msg->message == WM_CLOSE) {
            const bool has_modal_applet =
                controller_applet || profile_select_applet || cabinet_applet || error_applet;
            if (has_modal_applet) {
                m_is_closing_window = true;
                if (controller_applet) {
                    controller_applet->reject();
                }
                if (profile_select_applet) {
                    profile_select_applet->reject();
                }
                if (cabinet_applet) {
                    cabinet_applet->reject();
                }
                if (error_applet) {
                    error_applet->reject();
                }
                QMetaObject::invokeMethod(
                    this, [this]() { close(); }, Qt::QueuedConnection);
                if (result != nullptr) {
                    *result = 0;
                }
                return true;
            }
        }
    }
    return QMainWindow::nativeEvent(eventType, message, result);
}
#endif

void MainWindow::PrepareForProcessExit() {
    if (m_process_exit_prepared) {
        return;
    }
    m_process_exit_prepared = true;
    m_is_closing_window = true;

    if (m_tray_icon) {
        m_tray_icon->hide();
    }
    ShutdownSingleInstanceListener();
    status_bar_update_timer.stop();
    update_input_timer.stop();
    mouse_hide_timer.stop();
    shutdown_timer.stop();

    UpdateUISettings();
    if (game_list) {
        game_list->CancelPopulate();
        game_list->SaveInterfaceLayout();
    }
    SaveFooterSettings();
    UISettings::SaveWindowState();
    hotkey_registry.SaveHotkeys();

    // Unload controllers early
    if (controller_dialog) {
        controller_dialog->UnloadController();
    }
    if (game_list) {
        game_list->UnloadController();
    }

    if (controller_applet) {
        controller_applet->reject();
    }
    if (profile_select_applet) {
        profile_select_applet->reject();
    }
    if (cabinet_applet) {
        cabinet_applet->reject();
    }
    if (error_applet) {
        error_applet->reject();
    }
    WebBrowserRequestExit();
    CancelAndWaitNANDInstall();

    // A-13: stop and join background workers before QtCommon/Core teardown.
    m_addons_stop.store(true, std::memory_order_release);
    ++m_addons_scan_gen;
    TitleDB::TitleDatabase::ShutdownIfCreated();
    StormCatalogCache::ShutdownIfCreated();
    StormGamesWorldDialog::StopBackgroundScanner();
    if (m_addons_worker) {
        m_addons_worker->WaitForRequests();
        m_addons_worker.reset();
    }
    if (m_audio_warmup_thread.joinable()) {
        m_audio_warmup_thread.request_stop();
        m_audio_warmup_thread.join();
    }

    // A-12: Always stop emulation and wait for EmuThread + ShutdownMainProcess(),
    // which destroys gpu_core/PipelineCache and drains serialization_thread before exit.
    if (play_time_manager) {
        play_time_manager->Stop();
    }
    if (QtCommon::emu_thread != nullptr || emulation_running) {
        LOG_INFO(Frontend, "PrepareForProcessExit: stopping emulation");
        ShutdownGame();
    }
    if (QtCommon::system) {
        QtCommon::system->DetachDebugger();
        QtCommon::system->ShutdownMainProcess();
    }
    if (play_time_manager) {
        play_time_manager->Save();
    }

    Core::FlushPendingSaveStates();
    RestoreSessionSettings();
    Settings::RestoreGlobalState(false);
    if (config) {
        config->SaveAllValues();
    }
#ifdef _WIN32
    // Arm the exit watchdog right after all saves and configs are flushed so even a hang
    // in UnloadInputDevices() or Network::Shutdown() cannot leave a zombie process.
    StormWin::ArmExitWatchdog(7000, 0);
#endif

    if (render_window) {
        render_window->close();
    }
    if (multiplayer_state) {
        multiplayer_state->Close();
    }
    if (QtCommon::system) {
        QtCommon::system->HIDCore().UnloadInputDevices();
    }
    Network::Shutdown();
    CrashReportDialog::ClearSessionActive();
}

void MainWindow::closeEvent(QCloseEvent* event) {
    m_is_closing_window = true;
    if (!(qGuiApp && qGuiApp->isSavingSession()) && !ConfirmClose()) {
        m_is_closing_window = false;
        event->ignore();
        return;
    }

    PrepareForProcessExit();

#ifdef _WIN32
    // Issue #98: Arm a 7-second cancellable Win32 exit watchdog immediately after configs,
    // caches, playtime, and save states are flushed so a hung Qt event loop or driver thread
    // never leaves a background zombie process on Windows 11.
    StormWin::ArmExitWatchdog(7000, 0);
#endif

    QWidget::closeEvent(event);
#ifdef _WIN32
    Common::Log::SetColorConsoleBackendEnabled(false);
    FreeConsole();
#endif
    QCoreApplication::quit();
}

void MainWindow::resizeEvent(QResizeEvent* event) {
    if (loading_screen && loading_screen->isVisible()) {
        loading_screen->setGeometry(ui->centralwidget->rect());
    }
    if (in_game_notification && in_game_notification->isVisible()) {
        in_game_notification->RepositionToParent();
    }
    UpdateStatusBarResponsiveVisibility();
    emit sizeChanged(event->size());
}

void MainWindow::moveEvent(QMoveEvent* event) {
    if (in_game_notification && in_game_notification->isVisible()) {
        in_game_notification->RepositionToParent();
    }
    auto window_frame_height = frameGeometry().height() - geometry().height();
    emit positionChanged(event->pos() - QPoint{0, window_frame_height});
}

void MainWindow::AcceptDropEvent(QDropEvent* event) {
    if (event->mimeData() && event->mimeData()->hasUrls() && !event->mimeData()->urls().isEmpty()) {
        event->setDropAction(Qt::DropAction::LinkAction);
        event->accept();
    }
}

bool MainWindow::DropAction(QDropEvent* event) {
    if (!event->mimeData() || !event->mimeData()->hasUrls() || event->mimeData()->urls().isEmpty()) {
        return false;
    }

    const auto urls = event->mimeData()->urls();
    QStringList file_paths;
    QStringList dir_paths;
    for (const auto& url : urls) {
        const QString path = url.toLocalFile();
        if (path.isEmpty()) continue;
        QFileInfo fi(path);
        if (fi.isDir()) {
            dir_paths.append(path);
        } else if (fi.isFile()) {
            file_paths.append(path);
        }
    }

    bool handled = false;

    // Law 22: Dropped directories -> add each to game directories
    if (!dir_paths.isEmpty()) {
        for (const QString& dir_path : dir_paths) {
            const QString clean_path = QDir::cleanPath(dir_path);
            const std::string path_str = clean_path.toStdString();
            const auto it = std::find_if(UISettings::values.game_dirs.begin(),
                                         UISettings::values.game_dirs.end(),
                                         [&](const UISettings::GameDir& d) {
                                             return QDir::cleanPath(QString::fromStdString(d.path)).compare(clean_path, Qt::CaseInsensitive) == 0;
                                         });
            if (it == UISettings::values.game_dirs.end()) {
                UISettings::GameDir game_dir{path_str, true, true};
                UISettings::values.game_dirs.append(game_dir);
            } else {
                it->expanded = true;
                it->deep_scan = true;
            }
        }
        game_list->SchedulePopulateAsync();
        OnSaveConfig();
        handled = true;
    }

    // Law 22: Dropped files -> single boots game/amiibo, multi installs to NAND
    if (!file_paths.isEmpty()) {
        if (file_paths.size() == 1) {
            const QString& filename = file_paths.first();
            if (emulation_running && QFileInfo(filename).suffix().compare(QStringLiteral("bin"), Qt::CaseInsensitive) == 0) {
                LoadAmiibo(filename);
                return true;
            } else {
                if (ConfirmChangeGame()) {
                    BootGame(filename, ApplicationAppletParameters());
                }
                return true;
            }
        } else {
            InstallFilesToNAND(file_paths);
            return true;
        }
    }

    return handled;
}

void MainWindow::dropEvent(QDropEvent* event) {
    DropAction(event);
}

void MainWindow::dragEnterEvent(QDragEnterEvent* event) {
    AcceptDropEvent(event);
}

void MainWindow::dragMoveEvent(QDragMoveEvent* event) {
    AcceptDropEvent(event);
}


bool MainWindow::ConfirmChangeGame() {
    if (QtCommon::emu_thread == nullptr)
        return true;

    // Use custom question to link controller navigation
    return question(
        this, QStringLiteral("STORM SWITCH"),
        StormLang(
            QStringLiteral("Вы действительно хотите остановить эмуляцию?\nВсе несохраненные данные будут потеряны."),
            QStringLiteral("Are you sure you want to stop emulation?\nAll unsaved data will be lost."),
            QStringLiteral("Möchten Sie die Emulation wirklich stoppen?\nAlle nicht gespeicherten Daten gehen verloren."),
            QStringLiteral("Voulez-vous vraiment arrêter l'émulation ?\nToutes les données non enregistrées seront perdues."),
            QStringLiteral("您确定要停止模拟吗？\n所有未保存的数据都将丢失。"),
            QStringLiteral("エミュレーションを本当に停止しますか？\n保存されていないデータはすべて失われます。")
        ),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);
}

bool MainWindow::ConfirmForceLockedExit() {
    if (QtCommon::emu_thread == nullptr)
        return true;

    const auto text = StormLang(
        QStringLiteral("Запущенное приложение запросило запрет на выход из STORM SWITCH.\n\n"
                       "Вы действительно хотите принудительно завершить работу и выйти?"),
        QStringLiteral("The running application has requested not to exit STORM SWITCH.\n\n"
                       "Are you sure you want to force exit?"),
        QStringLiteral("Die laufende Anwendung hat angefordert, STORM SWITCH nicht zu beenden.\n\n"
                       "Möchten Sie das Beenden wirklich erzwingen?"),
        QStringLiteral("L'application en cours a demandé à ne pas quitter STORM SWITCH.\n\n"
                       "Voulez-vous vraiment forcer la fermeture ?"),
        QStringLiteral("正在运行的应用程序已请求禁止退出 STORM SWITCH。\n\n"
                       "您确定要强制退出吗？"),
        QStringLiteral("実行中のアプリケーションが STORM SWITCH の終了禁止を要求しました。\n\n"
                       "本当に強制終了しますか？")
    );

    return question(this, QStringLiteral("STORM SWITCH"), text);
}

void MainWindow::RequestGameExit() {
    if (!QtCommon::system->IsPoweredOn())
        return;

    QtCommon::system->SetExitRequested(true);
    QtCommon::system->GetAppletManager().RequestExit();
}

void MainWindow::filterBarSetChecked(bool state) {
    ui->action_Show_Filter_Bar->setChecked(state);
    emit(OnToggleFilterBar());
}

static void AdjustLinkColor() {
    QPalette new_pal(qApp->palette());
    const bool is_dark = UISettings::IsDarkTheme();
    const QColor text_col = is_dark ? QColor(255, 255, 255, 255) : QColor(0, 0, 0, 255);

    if (is_dark)
        new_pal.setColor(QPalette::Link, QColor(StormTheme::GetThemePalette().accent));
    else
        new_pal.setColor(QPalette::Link, QColor(StormTheme::GetThemePalette().accent).darker(115));

    for (const auto grp : {QPalette::Active, QPalette::Inactive, QPalette::Disabled}) {
        new_pal.setColor(grp, QPalette::WindowText, text_col);
        new_pal.setColor(grp, QPalette::Text, text_col);
        new_pal.setColor(grp, QPalette::ButtonText, text_col);
        new_pal.setColor(grp, QPalette::BrightText, text_col);
        new_pal.setColor(grp, QPalette::PlaceholderText, text_col);
        new_pal.setColor(grp, QPalette::ToolTipText, text_col);
    }

    qApp->setPalette(new_pal);
}

void MainWindow::UpdateUITheme() {
    const QString default_theme = QString::fromUtf8(UISettings::themes[size_t(UISettings::default_theme)].second);
    QString current_theme = QString::fromStdString(UISettings::values.theme);

    if (current_theme.isEmpty())
        current_theme = default_theme;

    // Backward compatibility mappings
    if (current_theme == QStringLiteral("storm_aurora")) {
        current_theme = QStringLiteral("storm_flagship");
    } else if (current_theme == QStringLiteral("storm_warhammer_40k")) {
        current_theme = QStringLiteral("storm_warhammer40k");
    }

    // Gate QIcon::setThemeName behind a static cache check to prevent CPU SVG cache purging
    static QString s_last_icon_theme;
    if (s_last_icon_theme != current_theme) {
        s_last_icon_theme = current_theme;
        QIcon::setThemeName(current_theme);
        StormIcons::ClearCache();
#ifndef _WIN32
        QIcon::setThemeSearchPaths(QStringList(QStringLiteral(":/icons")));
#endif
    }
    AdjustLinkColor();

    if (current_theme != default_theme) {
        QString theme_uri{QStringLiteral(":%1/style.qss").arg(current_theme)};
        QFile f(theme_uri);
        if (!f.open(QFile::ReadOnly | QFile::Text)) {
            LOG_ERROR(Frontend, "Unable to open style \"{}\", fallback to the default theme",
                      UISettings::values.theme);
            current_theme = default_theme;
        }
    }

    // In-memory cache for raw QSS stylesheets to eliminate redundant QRC file I/O
    static std::unordered_map<std::string, QString> s_qss_raw_cache;
    const std::string theme_key = current_theme.toStdString();
    auto it = s_qss_raw_cache.find(theme_key);
    QString raw_stylesheet;
    if (it != s_qss_raw_cache.end()) {
        raw_stylesheet = it->second;
    } else {
        QString theme_uri{QStringLiteral(":%1/style.qss").arg(current_theme)};
        QFile f(theme_uri);
        if (f.open(QFile::ReadOnly | QFile::Text)) {
            QTextStream ts(&f);
            raw_stylesheet = ts.readAll();
            s_qss_raw_cache[theme_key] = raw_stylesheet;
        } else {
            LOG_ERROR(Frontend, "Unable to set style \"{}\", stylesheet file not found",
                      UISettings::values.theme);
        }
    }

    static std::string s_last_applied_qss_key;
    if (!raw_stylesheet.isEmpty()) {
        const auto pal = StormTheme::GetThemePalette();
        const QString accent_color = pal.accent.isEmpty() ? QStringLiteral("#8B5CF6") : pal.accent;
        const QString font_family = StormDesign::ResolveActiveUiFontFamily();
        const std::string design_id = StormDesign::GetActiveDesignId();
        const std::string assembled_key =
            theme_key + "|" + accent_color.toStdString() + "|" + design_id + "|" +
            font_family.toStdString();

        static std::string s_last_icon_palette_key;
        const std::string icon_palette_key = theme_key + "|" + accent_color.toStdString();
        if (s_last_icon_palette_key != icon_palette_key) {
            s_last_icon_palette_key = icon_palette_key;
            StormIcons::ClearCache();
        }

        // A-10: cache the assembled global QSS so theme switches and redundant UpdateUITheme()
        // calls do not re-run 48 case-insensitive replacements over the full theme stylesheet.
        static std::unordered_map<std::string, QString> s_qss_assembled_cache;
        QString stylesheet;
        if (const auto assembled_it = s_qss_assembled_cache.find(assembled_key);
            assembled_it != s_qss_assembled_cache.end()) {
            stylesheet = assembled_it->second;
        } else {
            stylesheet = raw_stylesheet;

            const QColor acc(accent_color);
            const QString accent_light = acc.lighter(pal.is_light ? 115 : 130).name();
            const QString accent_dark = acc.darker(pal.is_light ? 125 : 140).name();
            const int r = acc.red();
            const int g = acc.green();
            const int b = acc.blue();
            const QString rgb_str = QStringLiteral("%1, %2, %3").arg(r).arg(g).arg(b);

            // Universal primary accent replacement across all 11 themes
            for (const QString& token : {
                QStringLiteral("#8B5CF6"), QStringLiteral("#b388ff"), QStringLiteral("#7c4dff"),
                QStringLiteral("#7c3aed"), QStringLiteral("#9d71fa"), QStringLiteral("#00f2fe"),
                QStringLiteral("#00F0FF"), QStringLiteral("#00e5ff"), QStringLiteral("#00d2ff"),
                QStringLiteral("#00c6ff"), QStringLiteral("#0284c7"), QStringLiteral("#38bdf8"),
                QStringLiteral("#3b82f6"), QStringLiteral("#06b6d4"), QStringLiteral("#6366f1")
            }) {
                stylesheet.replace(token, accent_color, Qt::CaseInsensitive);
            }

            // Light / hover accent replacements
            for (const QString& token : {
                QStringLiteral("#a78bfa"), QStringLiteral("#d1b3ff"), QStringLiteral("#b493fc"),
                QStringLiteral("#c4b5fd"), QStringLiteral("#ddd6fe"), QStringLiteral("#38f8ff"),
                QStringLiteral("#4df6fe"), QStringLiteral("#5efce8"), QStringLiteral("#66f6ff"),
                QStringLiteral("#7dd3fc"), QStringLiteral("#60a5fa"), QStringLiteral("#818cf8"),
                QStringLiteral("#22d3ee"), QStringLiteral("#c084fc")
            }) {
                stylesheet.replace(token, accent_light, Qt::CaseInsensitive);
            }

            // Dark / pressed accent replacements
            for (const QString& token : {
                QStringLiteral("#6d28d9"), QStringLiteral("#5b21b6"), QStringLiteral("#4c1d95"),
                QStringLiteral("#581c87"), QStringLiteral("#6b21a8"), QStringLiteral("#0369a1"),
                QStringLiteral("#075985"), QStringLiteral("#1d4ed8"), QStringLiteral("#1e40af"),
                QStringLiteral("#2563eb"), QStringLiteral("#0088cc"), QStringLiteral("#006699")
            }) {
                stylesheet.replace(token, accent_dark, Qt::CaseInsensitive);
            }

            // Translucent RGBA replacements across all themes
            for (const QString& rgba_token : {
                QStringLiteral("179, 136, 255"), QStringLiteral("139, 92, 246"), QStringLiteral("124, 58, 237"),
                QStringLiteral("0, 240, 255"), QStringLiteral("0, 242, 254"), QStringLiteral("0, 229, 255"),
                QStringLiteral("0, 210, 255"), QStringLiteral("14, 165, 233"), QStringLiteral("56, 189, 248"),
                QStringLiteral("2, 132, 199")
            }) {
                stylesheet.replace(rgba_token, rgb_str, Qt::CaseInsensitive);
            }

            const QString accent_fg = StormTheme::ContrastTextForHex(accent_color);
            stylesheet += QStringLiteral(
                "\n/* Dynamic Accent & Focus Rules */\n"
                "QLineEdit:focus, QComboBox:focus, QSpinBox:focus, QDoubleSpinBox:focus, QPushButton:focus { border-color: %1 !important; }\n"
                "QMenu::item:selected { background-color: %1 !important; color: %2 !important; }\n"
                "QScrollBar::handle:vertical:hover, QScrollBar::handle:horizontal:hover { background: %1 !important; }\n"
                "QProgressBar::chunk { background-color: %1 !important; }\n"
            ).arg(accent_color, accent_fg);

            stylesheet.replace(
                QStringLiteral("font-family: \"Segoe UI\", \"Outfit\", -apple-system, BlinkMacSystemFont, Roboto, sans-serif;"),
                QStringLiteral("font-family: \"%1\", \"Segoe UI\", \"Outfit\", -apple-system, BlinkMacSystemFont, Roboto, sans-serif;").arg(font_family));

            stylesheet.append(StormDesign::BuildMainWindowDesignOverlay(pal, design_id));
            stylesheet.append(QStringLiteral("\n") + StormDesign::BuildUniversalFontQss(font_family));

            if (s_qss_assembled_cache.size() >= 32) {
                s_qss_assembled_cache.clear();
            }
            s_qss_assembled_cache.emplace(assembled_key, stylesheet);
        }

        // Apply matching QPalette so native Qt subwidgets never fall back to Windows white
        QPalette app_palette = qApp->palette();
        const QColor bg_col(pal.bg);
        const QColor surface_col(pal.surface);
        const QColor card_col(pal.card);
        const QColor text_col(pal.textPrimary);
        const QColor text_sec(pal.textSecondary);
        const QColor accent_col(accent_color);

        app_palette.setColor(QPalette::Window, bg_col);
        app_palette.setColor(QPalette::WindowText, text_col);
        app_palette.setColor(QPalette::Base, surface_col);
        app_palette.setColor(QPalette::AlternateBase, card_col);
        app_palette.setColor(QPalette::ToolTipBase, surface_col);
        app_palette.setColor(QPalette::ToolTipText, text_col);
        app_palette.setColor(QPalette::Text, text_col);
        app_palette.setColor(QPalette::Button, surface_col);
        app_palette.setColor(QPalette::ButtonText, text_col);
        app_palette.setColor(QPalette::BrightText, Qt::white);
        app_palette.setColor(QPalette::Highlight, accent_col);
        app_palette.setColor(QPalette::HighlightedText,
                             QColor(StormTheme::ContrastTextForHex(accent_color)));
        app_palette.setColor(QPalette::PlaceholderText, text_sec);
        qApp->setPalette(app_palette);

        QFont app_font(font_family, 9);
        app_font.setStyleHint(QFont::SansSerif);

        // Flush Qt6 QStyleSheetStyle font cache only when switching away from a previously applied font
        static QString s_last_applied_font_family;
        const bool font_changed =
            !s_last_applied_font_family.isEmpty() && s_last_applied_font_family != font_family;
        if (font_changed) {
            qApp->setStyleSheet(QString());
            s_last_applied_qss_key.clear();
        }
        s_last_applied_font_family = font_family;
        if (qApp->font().family() != font_family) {
            qApp->setFont(app_font);
        }
        StormDesign::PropagateFontToWidgetTree(this, font_family, render_window);
        if (ui && ui->menubar && ui->menubar->font().family() != font_family) {
            QFont menu_fnt(font_family, 9);
            menu_fnt.setWeight(QFont::DemiBold);
            ui->menubar->setFont(menu_fnt);
        }
        if (m_tray_menu && m_tray_menu->font().family() != font_family) {
            m_tray_menu->setFont(app_font);
        }
        if (s_last_applied_qss_key != assembled_key) {
            s_last_applied_qss_key = assembled_key;
            qApp->setStyleSheet(stylesheet);
        }
        update();
        m_last_status_style_key.clear();
    } else {
        LOG_ERROR(Frontend, "Unable to set style \"{}\", stylesheet file not found",
                  UISettings::values.theme);
        s_last_applied_qss_key.clear();
        qApp->setStyleSheet({});
        setStyleSheet({});
    }

#ifdef _WIN32
    ApplyGlobalDarkTitlebar(UISettings::IsDarkTheme());
#endif

    // A-10: QMenu#StormSystemTrayMenu and QWidget#StormVolumePopup are styled via the single
    // global stylesheet above; only propagate font changes to the popup if it exists.
    UpdateVolumePopupStyle();
    ScheduleStatusBarResponsiveUpdate();
}


void MainWindow::UpdateVolumePopupStyle() {
    if (!volume_popup) {
        return;
    }
    const QString ui_font = StormDesign::ResolveActiveUiFontFamily();
    StormDesign::PropagateFontToWidgetTree(volume_popup, ui_font);
}


void MainWindow::SetDiscordEnabled([[maybe_unused]] bool state) {
#ifdef USE_DISCORD_PRESENCE
    if (state)
        discord_rpc = std::make_unique<DiscordRPC::DiscordImpl>(*QtCommon::system);
    else
        discord_rpc = std::make_unique<DiscordRPC::NullImpl>();
#else
    discord_rpc = std::make_unique<DiscordRPC::NullImpl>();
#endif
    discord_rpc->Update();
}

void MainWindow::SetGamemodeEnabled(bool state) {
    if (emulation_running) {
        if (state)
            Common::FeralGamemode::Start();
        else
            Common::FeralGamemode::Stop();
    }
}

void MainWindow::changeEvent(QEvent* event) {
    if (event->type() == QEvent::WindowDeactivate ||
        (event->type() == QEvent::ActivationChange && !isActiveWindow())) {
        SetMouseCaptureState(false, false);
    }
    if (event->type() == QEvent::WindowStateChange) {
        if (isMinimized()) {
            SetMouseCaptureState(false, false);
            if (!emulation_running) {
                update_input_timer.stop();
            }
        } else if (isVisible()) {
            if (!update_input_timer.isActive()) {
                update_input_timer.start();
            }
        }
        QPointer<MainWindow> safe_this(this);
        QTimer::singleShot(0, this, [safe_this]() {
            if (safe_this) {
                safe_this->UpdateStatusBarResponsiveVisibility();
            }
        });
    } else if (event->type() == QEvent::LanguageChange || event->type() == QEvent::StyleChange ||
               event->type() == QEvent::FontChange || event->type() == QEvent::LayoutDirectionChange) {
        ScheduleStatusBarResponsiveUpdate();
    }
#ifdef __unix__
    // PaletteChange event appears to only reach so far into the GUI, explicitly asking to
    // UpdateUITheme is a decent work around
    if (event->type() == QEvent::PaletteChange) {
        const QPalette test_palette(qApp->palette());
        const QString current_theme = QString::fromStdString(UISettings::values.theme);
        // Keeping eye on QPalette::Window to avoid looping. QPalette::Text might be useful too
        static QColor last_window_color;
        const QColor window_color = test_palette.color(QPalette::Active, QPalette::Window);
        if (last_window_color != window_color && (current_theme == QStringLiteral("default") ||
                                                  current_theme == QStringLiteral("colorful"))) {
            UpdateUITheme();
        }
        last_window_color = window_color;
    }
#endif // __unix__
    QWidget::changeEvent(event);
}
void MainWindow::showEvent(QShowEvent* event) {
    QMainWindow::showEvent(event);
#ifdef _WIN32
    StormWin::UpdatePrimaryInstanceHwnd(reinterpret_cast<HWND>(winId()));
#endif
    if (!update_input_timer.isActive()) {
        update_input_timer.start();
    }
    UpdateStatusBarResponsiveVisibility();
    QPointer<MainWindow> safe_this(this);
    QTimer::singleShot(0, this, [safe_this]() {
        if (safe_this) {
            safe_this->UpdateStatusBarResponsiveVisibility();
        }
    });
}

void MainWindow::hideEvent(QHideEvent* event) {
    QMainWindow::hideEvent(event);
    if (!emulation_running) {
        update_input_timer.stop();
    }
}

Service::AM::FrontendAppletParameters MainWindow::ApplicationAppletParameters() {
    return Service::AM::FrontendAppletParameters{
        .applet_id = Service::AM::AppletId::Application,
        .applet_type = Service::AM::AppletType::Application,
    };
}

Service::AM::FrontendAppletParameters MainWindow::LibraryAppletParameters(
    u64 program_id, Service::AM::AppletId applet_id) {
    return Service::AM::FrontendAppletParameters{
        .program_id = program_id,
        .applet_id = applet_id,
        .applet_type = Service::AM::AppletType::LibraryApplet,
    };
}

void VolumeButton::wheelEvent(QWheelEvent* event) {

    int num_degrees = event->angleDelta().y() / 8;
    int num_steps = (num_degrees / 15) * scroll_multiplier;
    // Stated in QT docs: Most mouse types work in steps of 15 degrees, in which case the delta
    // value is a multiple of 120; i.e., 120 units * 1/8 = 15 degrees.

    if (num_steps > 0) {
        Settings::values.volume.SetValue(
            (std::min)(200, Settings::values.volume.GetValue() + num_steps));
    } else {
        Settings::values.volume.SetValue(
            (std::max)(0, Settings::values.volume.GetValue() + num_steps));
    }

    scroll_multiplier = (std::min)(MaxMultiplier, scroll_multiplier * 2);
    scroll_timer.start(100); // reset the multiplier if no scroll event occurs within 100 ms

    emit VolumeChanged();
    event->accept();
}

void VolumeButton::ResetMultiplier() {
    scroll_multiplier = 1;
}

#ifdef main
#undef main
#endif

#if !defined(QT_STATICPLUGIN) || defined(__APPLE__)
#define VMA_IMPLEMENTATION
#include "video_core/vulkan_common/vma.h"
#endif
