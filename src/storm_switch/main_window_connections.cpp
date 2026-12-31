// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "storm_switch/main_window_internal.h"

void MainWindow::LinkActionShortcut(QAction* action, const QString& action_name,
                                    const bool tas_allowed) {
    static const auto main_window = std::string("Main Window");
    action->setShortcut(hotkey_registry.GetKeySequence(main_window, action_name.toStdString()));
    action->setShortcutContext(
        hotkey_registry.GetShortcutContext(main_window, action_name.toStdString()));
    action->setAutoRepeat(false);

    this->addAction(action);

    auto* controller =
        QtCommon::system->HIDCore().GetEmulatedController(Core::HID::NpadIdType::Player1);
    const auto* controller_hotkey =
        hotkey_registry.GetControllerHotkey(main_window, action_name.toStdString(), controller);
    connect(
        controller_hotkey, &ControllerShortcut::Activated, this,
        [action, tas_allowed, this] {
            auto [tas_status, current_tas_frame, total_tas_frames] =
                input_subsystem->GetTas()->GetStatus();
            if (tas_allowed || tas_status == InputCommon::TasInput::TasState::Stopped) {
                action->trigger();
            }
        },
        Qt::QueuedConnection);
}

void MainWindow::InitializeHotkeys() {
    hotkey_registry.LoadHotkeys();

    LinkActionShortcut(ui->action_Load_File, QStringLiteral("Load File"));
    LinkActionShortcut(ui->action_Load_Amiibo, QStringLiteral("Load/Remove Amiibo"));
    if (quick_save_action) {
        LinkActionShortcut(quick_save_action, QStringLiteral("Quick Save (Experimental)"));
    }
    if (quick_load_action) {
        LinkActionShortcut(quick_load_action, QStringLiteral("Quick Load (Experimental)"));
    }
    LinkActionShortcut(ui->action_Exit, QStringLiteral("Exit STORM SWITCH"));
    LinkActionShortcut(ui->action_Restart, QStringLiteral("Restart Emulation"));
    LinkActionShortcut(ui->action_Pause, QStringLiteral("Continue/Pause Emulation"));
    LinkActionShortcut(ui->action_Stop, QStringLiteral("Stop Emulation"));
    LinkActionShortcut(ui->action_Show_Filter_Bar, QStringLiteral("Toggle Filter Bar"));
    LinkActionShortcut(ui->action_Show_Status_Bar, QStringLiteral("Toggle Status Bar"));
    LinkActionShortcut(ui->action_Show_Performance_Overlay,
                       QStringLiteral("Toggle Performance Overlay"));
    LinkActionShortcut(ui->action_Fullscreen, QStringLiteral("Fullscreen"));
    LinkActionShortcut(ui->action_Capture_Screenshot, QStringLiteral("Capture Screenshot"));
    LinkActionShortcut(ui->action_Translate_Screen, QStringLiteral("Translate Screen"));
    LinkActionShortcut(ui->action_TAS_Start, QStringLiteral("TAS Start/Stop"), true);
    LinkActionShortcut(ui->action_TAS_Record, QStringLiteral("TAS Record"), true);
    LinkActionShortcut(ui->action_TAS_Reset, QStringLiteral("TAS Reset"), true);
    LinkActionShortcut(ui->action_View_Lobby, QStringLiteral("Browse Public Game Lobby"));
    LinkActionShortcut(ui->action_Start_Room, QStringLiteral("Create Room"));
    LinkActionShortcut(ui->action_Connect_To_Room, QStringLiteral("Direct Connect to Room"));
    LinkActionShortcut(ui->action_Show_Room, QStringLiteral("Show Current Room"));
    LinkActionShortcut(ui->action_Leave_Room, QStringLiteral("Leave Room"));
    LinkActionShortcut(ui->action_Configure, QStringLiteral("Configure"));
    LinkActionShortcut(ui->action_Configure_Current_Game, QStringLiteral("Configure Current Game"));

    auto tesla_toggle = [this]() {
        if (!perf_overlay) return;
        if (!perf_overlay->isVisible()) {
            perf_overlay->SetExpanded(true);
            ui->action_Show_Performance_Overlay->setChecked(true);
            perf_overlay->show();
        } else if (!perf_overlay->IsExpanded()) {
            perf_overlay->SetExpanded(true);
        } else {
            ui->action_Show_Performance_Overlay->setChecked(false);
            perf_overlay->hide();
        }
    };

    auto* tesla_ctrl_f1 = new QShortcut(QKeySequence(QStringLiteral("Ctrl+F1")), this);
    connect(tesla_ctrl_f1, &QShortcut::activated, this, tesla_toggle);

    // Quick Settings Sidebar moved to F3 so F9 belongs exclusively to Auto-Translator and F10 to Docked Mode
    auto* shortcut_sidebar_f3 = new QShortcut(QKeySequence(Qt::Key_F3), this);
    shortcut_sidebar_f3->setContext(Qt::ApplicationShortcut);
    connect(shortcut_sidebar_f3, &QShortcut::activated, this, &MainWindow::OnToggleInGameSidebar);

    auto toggle_radial = [this]() {
        if (!quick_radial_overlay) {
            QuickRadialOverlay::Callbacks cb{};
            cb.on_quick_save = [this] { OnQuickSave(); };
            cb.on_quick_load = [this] { OnQuickLoad(); };
            cb.on_open_cheats = [this] { OnCheatsDialog(); };
            cb.on_open_bottleneck = [this] {
                auto* dlg = new BottleneckInspectorDialog(
                    this, QtCommon::system ? QtCommon::system->GetApplicationProcessProgramID() : 0);
                dlg->setAttribute(Qt::WA_DeleteOnClose);
                dlg->show();
            };
            cb.on_dismiss = [this] {
                if (render_window) render_window->setFocus();
            };
            quick_radial_overlay = new QuickRadialOverlay(this, std::move(cb));
        }
        quick_radial_overlay->ToggleOverlay();
    };
    auto* sc_radial = new QShortcut(QKeySequence(QStringLiteral("Ctrl+Alt+O")), this);
    sc_radial->setContext(Qt::ApplicationShortcut);
    connect(sc_radial, &QShortcut::activated, this, toggle_radial);
    if (ui->menu_View) {
        auto* act_radial = ui->menu_View->addAction(
            StormLang(QStringLiteral("Быстрое меню оверлея (Ctrl+Alt+O)"),
                      QStringLiteral("Quick Radial Overlay (Ctrl+Alt+O)")));
        connect(act_radial, &QAction::triggered, this, toggle_radial);
        auto* act_prof = ui->menu_View->addAction(
            StormLang(QStringLiteral("Профилировщик кадров и Bug Bundle..."),
                      QStringLiteral("Live Bottleneck Inspector and Bug Bundle...")));
        connect(act_prof, &QAction::triggered, this, [this] {
            auto* dlg = new BottleneckInspectorDialog(
                this, QtCommon::system ? QtCommon::system->GetApplicationProcessProgramID() : 0);
            dlg->setAttribute(Qt::WA_DeleteOnClose);
            dlg->show();
        });
        auto* act_rec = ui->menu_View->addAction(
            StormLang(QStringLiteral("Запись геймплея (Ctrl+Alt+R)"),
                      QStringLiteral("Record Gameplay (Ctrl+Alt+R)")));
        connect(act_rec, &QAction::triggered, this, [this] { CaptureControlsHelper::ToggleRecording(this); });
        auto* act_rep = ui->menu_View->addAction(
            StormLang(QStringLiteral("Сохранить Instant Replay 30с (Ctrl+Alt+S)"),
                      QStringLiteral("Save 30s Instant Replay (Ctrl+Alt+S)")));
        connect(act_rep, &QAction::triggered, this, [this] { CaptureControlsHelper::SaveInstantReplayClip(this, 30U); });
        auto* act_gl = ui->menu_View->addAction(
            StormLang(QStringLiteral("ИИ-переводчик Offline и глоссарий..."),
                      QStringLiteral("Offline AI Translator and Glossary...")));
        connect(act_gl, &QAction::triggered, this, [this] {
            OfflineTranslatorHelper::ShowOfflineAiGlossaryDialog(
                this, QtCommon::system ? QtCommon::system->GetApplicationProcessProgramID() : 0);
        });
    }
    auto* sc_rec = new QShortcut(QKeySequence(QStringLiteral("Ctrl+Alt+R")), this);
    sc_rec->setContext(Qt::ApplicationShortcut);
    connect(sc_rec, &QShortcut::activated, this, [this] { CaptureControlsHelper::ToggleRecording(this); });
    auto* sc_rep = new QShortcut(QKeySequence(QStringLiteral("Ctrl+Alt+S")), this);
    sc_rep->setContext(Qt::ApplicationShortcut);
    connect(sc_rep, &QShortcut::activated, this, [this] { CaptureControlsHelper::SaveInstantReplayClip(this, 30U); });

    if (auto* p1 = QtCommon::system->HIDCore().GetEmulatedController(Core::HID::NpadIdType::Player1)) {
        auto* sc_plus = new ControllerShortcut(p1);
        sc_plus->SetKey("L+R+Plus");
        sc_plus->setParent(this);
        connect(sc_plus, &ControllerShortcut::Activated, this, &MainWindow::OnToggleInGameSidebar,
                Qt::QueuedConnection);

        auto* sc_r3 = new ControllerShortcut(p1);
        sc_r3->SetKey("L+R+Right_Stick");
        sc_r3->setParent(this);
        connect(sc_r3, &ControllerShortcut::Activated, this, &MainWindow::OnToggleInGameSidebar,
                Qt::QueuedConnection);
    }

    // Quick Save (F5) and Quick Load (F7) are managed via HotkeyRegistry & LinkActionShortcut

    static const QString main_window = QStringLiteral("Main Window");
    const auto connect_shortcut = [&]<typename Fn>(const QString& action_name, const Fn& function) {
        const auto* hotkey =
            hotkey_registry.GetHotkey(main_window.toStdString(), action_name.toStdString(), this);
        auto* controller =
            QtCommon::system->HIDCore().GetEmulatedController(Core::HID::NpadIdType::Player1);
        const auto* controller_hotkey = hotkey_registry.GetControllerHotkey(
            main_window.toStdString(), action_name.toStdString(), controller);
        connect(hotkey, &QShortcut::activated, this, function);
        connect(controller_hotkey, &ControllerShortcut::Activated, this, function,
                Qt::QueuedConnection);
    };

    connect_shortcut(QStringLiteral("Exit Fullscreen"), [&] {
        if (render_window && render_window->IsMouseCaptured()) {
            render_window->SetUserReleasedCapture(true);
            SetMouseCaptureState(false, true);
            return;
        }
        if (emulation_running && ui->action_Fullscreen->isChecked()) {
            ui->action_Fullscreen->setChecked(false);
            ToggleFullscreen();
        }
    });
    connect_shortcut(QStringLiteral("Change Adapting Filter"), &MainWindow::OnToggleAdaptingFilter);
    connect_shortcut(QStringLiteral("Change Docked Mode"), &MainWindow::OnToggleDockedMode);
    connect_shortcut(QStringLiteral("Change GPU Mode"), &MainWindow::OnToggleGpuAccuracy);
    connect_shortcut(QStringLiteral("Audio Mute/Unmute"), &MainWindow::OnMute);
    connect_shortcut(QStringLiteral("Audio Volume Down"), &MainWindow::OnDecreaseVolume);
    connect_shortcut(QStringLiteral("Audio Volume Up"), &MainWindow::OnIncreaseVolume);

    connect_shortcut(QStringLiteral("Toggle Framerate Limit"), [this] {
        Settings::ToggleStandardMode();
        SetFPSSuffix();
    });

    connect_shortcut(QStringLiteral("Toggle Turbo Speed"), [this] {
        Settings::ToggleTurboMode();
        SetFPSSuffix();
    });

    connect_shortcut(QStringLiteral("Toggle Slow Speed"), [this] {
        Settings::ToggleSlowMode();
        SetFPSSuffix();
    });

    connect_shortcut(QStringLiteral("Toggle Renderdoc Capture"), [] {
        if (Settings::values.enable_renderdoc_hotkey) {
            QtCommon::system->GetRenderdocAPI().ToggleCapture();
        }
    });
    connect_shortcut(QStringLiteral("Toggle Mouse Panning"), [&] {
        const bool panning_now =
            Settings::values.mouse_mode.GetValue() == Settings::MouseMode::MousePanning ||
            Settings::values.mouse_panning.GetValue();
        if ((render_window && render_window->IsMouseCaptured()) || panning_now) {
            if (render_window) {
                render_window->SetUserReleasedCapture(true);
            }
            Settings::values.mouse_panning.SetValue(false);
            if (Settings::values.mouse_mode.GetValue() == Settings::MouseMode::MousePanning) {
                Settings::values.mouse_mode.SetValue(Settings::MouseMode::Off);
                Settings::values.mouse_enabled.SetValue(false);
            }
            if (QtCommon::system) {
                QtCommon::system->HIDCore().ReloadInputDevices();
            }
            SetMouseCaptureState(false, true);
            return;
        }
        Settings::values.mouse_mode.SetValue(Settings::MouseMode::MousePanning);
        Settings::values.mouse_panning.SetValue(true);
        Settings::values.mouse_enabled.SetValue(true);
        if (QtCommon::system) {
            QtCommon::system->HIDCore().ReloadInputDevices();
        }
        if (render_window) {
            render_window->SetUserReleasedCapture(false);
        }
        if (emulation_running && QtCommon::emu_thread && QtCommon::emu_thread->IsRunning()) {
            SetMouseCaptureState(true, true);
        }
    });
    connect_shortcut(QStringLiteral("Toggle Joy-Con 2 Mouse"), [&] {
        const bool is_jc2 = Settings::values.mouse_mode.GetValue() == Settings::MouseMode::JoyCon2Mouse;
        Settings::values.mouse_mode.SetValue(is_jc2 ? Settings::MouseMode::Off : Settings::MouseMode::JoyCon2Mouse);
        if (render_window) {
            render_window->SetUserReleasedCapture(is_jc2);
        }
        if (emulation_running && QtCommon::emu_thread && QtCommon::emu_thread->IsRunning()) {
            SetMouseCaptureState(!is_jc2, true);
        }
        UpdateStatusButtons();
    });
}

void MainWindow::SetDefaultUIGeometry() {
    const QRect screenRect = QGuiApplication::primaryScreen()->availableGeometry();
    const int preferred_w = std::max(1280, screenRect.width() * 2 / 3);
    const int preferred_h = std::max(800, screenRect.height() * 2 / 3);
    const int w = std::min(preferred_w, screenRect.width());
    const int h = std::min(preferred_h, screenRect.height());
    const int x = screenRect.x() + (screenRect.width() - w) / 2;
    const int y = screenRect.y() + (screenRect.height() - h) / 2;
    setGeometry(x, y, w, h);
}

void MainWindow::RestoreUIState() {
    setWindowFlags(windowFlags() & ~Qt::FramelessWindowHint);
    restoreGeometry(UISettings::values.geometry);
    // Work-around because the games list isn't supposed to be full screen
    if (isFullScreen()) {
        showNormal();
    }
    restoreState(UISettings::values.state);
    render_window->setWindowFlags(render_window->windowFlags() & ~Qt::FramelessWindowHint);
    render_window->restoreGeometry(UISettings::values.renderwindow_geometry);

    game_list->LoadInterfaceLayout();

    ui->action_Single_Window_Mode->setChecked(UISettings::values.single_window_mode.GetValue());
    ToggleWindowMode();

    ui->action_Fullscreen->setChecked(UISettings::values.fullscreen.GetValue());

    ui->action_Enable_Overlay_Applet->setChecked(Settings::values.enable_overlay.GetValue());

    ui->action_Show_Filter_Bar->setChecked(UISettings::values.show_filter_bar.GetValue());
    game_list->SetFilterVisible(ui->action_Show_Filter_Bar->isChecked());

    ui->action_Show_Status_Bar->setChecked(UISettings::values.show_status_bar.GetValue());
    statusBar()->setVisible(ui->action_Show_Status_Bar->isChecked());

    ui->action_Show_Performance_Overlay->setChecked(
        UISettings::values.show_perf_overlay.GetValue());
    if (perf_overlay)
        perf_overlay->setVisible(ui->action_Show_Performance_Overlay->isChecked());
    Debugger::ToggleConsole();
}

void MainWindow::OnAppFocusStateChanged(Qt::ApplicationState state) {
    if (state != Qt::ApplicationHidden && state != Qt::ApplicationInactive &&
        state != Qt::ApplicationActive) {
        LOG_DEBUG(Frontend, "ApplicationState unusual flag: {} ", state);
    }
    if (!emulation_running) {
        return;
    }
    if (state & (Qt::ApplicationHidden | Qt::ApplicationInactive)) {
        SetMouseCaptureState(false, false);
    } else if ((state & Qt::ApplicationActive) && QtCommon::emu_thread &&
               QtCommon::emu_thread->IsRunning() && Settings::IsAnyMouseModeActive() &&
               render_window && !render_window->IsUserReleasedCapture() &&
               !render_window->IsMouseCaptured() && !QApplication::activePopupWidget() &&
               !QApplication::activeModalWidget()) {
        SetMouseCaptureState(true, false);
    }
    if (UISettings::values.pause_when_in_background) {
        if (QtCommon::emu_thread->IsRunning() &&
            (state & (Qt::ApplicationHidden | Qt::ApplicationInactive))) {
            auto_paused = true;
            OnPauseGame();
        } else if (!QtCommon::emu_thread->IsRunning() && auto_paused &&
                   (state & Qt::ApplicationActive)) {
            auto_paused = false;
            OnStartGame();
        }
    }
    if (UISettings::values.mute_when_in_background) {
        if (!Settings::values.audio_muted.GetValue() &&
            (state & (Qt::ApplicationHidden | Qt::ApplicationInactive))) {
            Settings::values.audio_muted.SetValue(true);
            auto_muted = true;
        } else if (auto_muted && (state & Qt::ApplicationActive)) {
            Settings::values.audio_muted.SetValue(false);
            auto_muted = false;
        }
        UpdateVolumeUI();
        UpdateMuteButton();
    }
}

void MainWindow::ConnectWidgetEvents() {
    ui->menu_Cheats->menuAction()->setVisible(false);
    ui->menu_Cheats->setTitle(StormLangStorm11(
        QStringLiteral("&Читы"), QStringLiteral("&Cheats"),
        QStringLiteral("&Cheats"), QStringLiteral("&Codes de triche"),
        QStringLiteral("&作弊码"), QStringLiteral("&치트"),
        QStringLiteral("&チート"), QStringLiteral("&Trucos"),
        QStringLiteral("&Trucchi"), QStringLiteral("&Trapaças"),
        QStringLiteral("&चीट्स")));
    connect(game_list, &GameList::BootGame, this, &MainWindow::BootGameFromList);
    connect(game_list, &GameList::GameSelected, this, [this](u64 program_id, const QString& game_path) {
        if (program_id != 0) {
            m_current_addons_title_id = program_id;
            m_current_addons_game_path = game_path.toStdString();
            m_current_addons_game_name = QFileInfo(game_path).completeBaseName();
            UpdateAddonsStatusButton(m_current_addons_title_id, m_current_addons_game_name);
        }
    });
    connect(game_list, &GameList::GameChosen, this, [this](const QString& game_path, u64 program_id) {
        m_current_addons_game_path = game_path.toStdString();
        UpdateAddonsStatusButton(program_id, QFileInfo(game_path).completeBaseName());
        OnGameListLoadFile(game_path, program_id);
    });
    connect(game_list, &GameList::OpenDirectory, this, &MainWindow::OnGameListOpenDirectory);
    connect(game_list, &GameList::OpenFolderRequested, this, &MainWindow::OnGameListOpenFolder);
    connect(game_list, &GameList::OpenSaveSyncRequested, this,
            [this](u64 program_id) { OnOpenStormSaveSync(program_id); });
    connect(game_list, &GameList::OpenGameFixRequested, this,
            [this](u64 program_id, const QString& game_path) {
                ShowGameFixDialog(program_id, game_path, true /* force_show */);
            });
    connect(game_list, &GameList::OpenModManagerRequested, this,
            [this](u64 program_id, const QString& game_path) {
                const QString game_name = QFileInfo(game_path).completeBaseName();
                ModManagerDialog dialog(this, *QtCommon::system, program_id, game_path, game_name);
                dialog.exec();
                if (UISettings::values.is_game_list_reload_pending.exchange(false)) {
                    if (!game_list->RefreshTitle(program_id, true)) {
                        game_list->SchedulePopulateAsync();
                    }
                }
            });
    connect(game_list, &GameList::OpenCheatsRequested, this,
            [this](u64 program_id, const QString& game_path) {
                CheatsDialog dialog(this, *QtCommon::system, program_id, game_path);
                dialog.exec();
            });
    connect(game_list, &GameList::OpenTransferableShaderCacheRequested, this,
            [this](u64 program_id) { QtCommon::Path::OpenShaderCache(program_id, this); });
    connect(game_list, &GameList::ExportNxspackRequested, this, [this](u64 program_id) {
        const QString default_name = QStringLiteral("%1.nxspack").arg(program_id, 16, 16, QLatin1Char('0')).toUpper();
        const QString out_path = QFileDialog::getSaveFileName(
            this,
            StormLang(QStringLiteral("Экспорт переносимых шейдеров Vulkan (.nxspack)"),
                      QStringLiteral("Export Portable Vulkan Shaders (.nxspack)")),
            default_name,
            QStringLiteral("STORM Vulkan Shader Pack (*.nxspack)"));
        if (out_path.isEmpty()) {
            return;
        }
        const auto res = Vulkan::Nxspack::ExportNxspack(
            program_id, std::filesystem::path{Common::FS::ToU8String(out_path.toStdString())});
        if (res.ok) {
            QMessageBox::information(this, StormLang(QStringLiteral("Экспорт .nxspack"), QStringLiteral("Export .nxspack")),
                                     StormLang(QStringLiteral("Экспортировано шейдеров: %1."),
                                               QStringLiteral("Exported %1 shaders.")).arg(res.imported_entries));
        } else {
            QMessageBox::warning(this, StormLang(QStringLiteral("Экспорт .nxspack"), QStringLiteral("Export .nxspack")),
                                 QString::fromStdString(res.message));
        }
    });

    connect(game_list, &GameList::ImportNxspackRequested, this, [this](u64 program_id, bool merge) {
        const QString in_path = QFileDialog::getOpenFileName(
            this,
            merge ? StormLang(QStringLiteral("Объединить с пакетом шейдеров (.nxspack)"),
                              QStringLiteral("Merge Portable Vulkan Shaders (.nxspack)"))
                  : StormLang(QStringLiteral("Импортировать пакет шейдеров (.nxspack)"),
                              QStringLiteral("Import Portable Vulkan Shaders (.nxspack)")),
            QString{},
            QStringLiteral("STORM Vulkan Shader Pack (*.nxspack)"));
        if (in_path.isEmpty()) {
            return;
        }
        const auto res = Vulkan::Nxspack::ImportNxspack(
            program_id, std::filesystem::path{Common::FS::ToU8String(in_path.toStdString())}, merge);
        if (res.ok) {
            const QString msg = merge
                ? StormLang(QStringLiteral("Добавлено новых шейдеров: %1 (дубликатов пропущено: %2)."),
                            QStringLiteral("Merged %1 new shaders (%2 duplicates skipped)."))
                      .arg(res.imported_entries)
                      .arg(res.skipped_entries)
                : StormLang(QStringLiteral("Импортировано шейдеров: %1."),
                            QStringLiteral("Imported %1 shaders.")).arg(res.imported_entries);
            QMessageBox::information(this, QStringLiteral(".nxspack"), msg);
        } else {
            QMessageBox::warning(this, QStringLiteral(".nxspack"), QString::fromStdString(res.message));
        }
    });
    connect(game_list, &GameList::RemoveInstalledEntryRequested, this,
            &MainWindow::OnGameListRemoveInstalledEntry);
    connect(game_list, &GameList::RemoveFileRequested, this, &MainWindow::OnGameListRemoveFile);
    connect(game_list, &GameList::RemovePlayTimeRequested, this,
            &MainWindow::OnGameListRemovePlayTimeData);
    connect(game_list, &GameList::SetPlayTimeRequested, this, &MainWindow::OnGameListSetPlayTime);
    connect(game_list, &GameList::DumpRomFSRequested, this, &MainWindow::OnGameListDumpRomFS);
    connect(game_list, &GameList::VerifyIntegrityRequested, this,
            &MainWindow::OnGameListVerifyIntegrity);
    connect(game_list, &GameList::CopyTIDRequested, this, &MainWindow::OnGameListCopyTID);
    connect(game_list, &GameList::CreateShortcut, this, &MainWindow::OnGameListCreateShortcut);
    connect(game_list, &GameList::AddDirectory, this, &MainWindow::OnGameListAddDirectory);
    connect(game_list_placeholder, &GameListPlaceholder::AddDirectory, this,
            &MainWindow::OnGameListAddDirectory);
    connect(game_list, &GameList::ShowList, this, &MainWindow::OnGameListShowList);
    connect(game_list, &GameList::StatusMessage, this, [this](const QString& msg) {
        if (statusBar()) {
            if (msg.isEmpty()) {
                statusBar()->clearMessage();
            } else {
                statusBar()->showMessage(msg);
            }
        }
    });

    connect(game_list, &GameList::PopulatingCompleted, this, [this] {
        multiplayer_state->UpdateGameList(game_list->GetModel());
        if (statusBar()) {
            statusBar()->clearMessage();
        }
    });
    connect(game_list, &GameList::SaveConfig, this, &MainWindow::OnSaveConfig);
    connect(game_list, &GameList::ViewModeChanged, this, [this](Settings::GameListMode mode) {
        ui->action_Grid_View->setChecked(mode == Settings::GameListMode::GridView);
        ui->action_Tree_View->setChecked(mode == Settings::GameListMode::TreeView);
        ui->action_Carousel_View->setChecked(mode == Settings::GameListMode::CarouselView);
        ui->action_Show_Game_Name->setEnabled(mode != Settings::GameListMode::TreeView);
        CheckIconSize();
    });

    connect(game_list, &GameList::OpenPerGameGeneralRequested, this,
            &MainWindow::OnGameListOpenPerGameProperties);
    connect(game_list, &GameList::LinkToRyujinxRequested, this, &MainWindow::OnLinkToRyujinx);

    connect(this, &MainWindow::UpdateInstallProgress, this, &MainWindow::IncrementInstallProgress);

    // Software Keyboard Applet
    connect(this, &MainWindow::EmulationStarting, this, &MainWindow::SoftwareKeyboardExit);
    connect(this, &MainWindow::EmulationStopping, this, &MainWindow::SoftwareKeyboardExit);
    connect(this, &MainWindow::EmulationStarting, this, &MainWindow::RefreshRuntimeCheats);
    connect(this, &MainWindow::EmulationStopping, this, &MainWindow::ClearRuntimeCheats);


    connect(&status_bar_update_timer, &QTimer::timeout, this, &MainWindow::UpdateStatusBar);


    connect(this, &MainWindow::UpdateThemedIcons, multiplayer_state,

            &MultiplayerState::UpdateThemedIcons);

}


void MainWindow::RefreshRuntimeCheats() {
    ClearRuntimeCheats();

    if (!QtCommon::system) {
        return;
    }

    auto cheats = QtCommon::system->GetRuntimeCheats();
    if (!cheats.empty()) {
        runtime_cheat_menu = std::make_unique<RuntimeCheatMenu>(*ui->menu_Cheats, *QtCommon::system,
                                                                std::move(cheats));
    }
    ui->menu_Cheats->menuAction()->setVisible(runtime_cheat_menu != nullptr);
}

void MainWindow::ClearRuntimeCheats() {
    runtime_cheat_menu.reset();
    ui->menu_Cheats->clear();
    ui->menu_Cheats->menuAction()->setVisible(false);
}

bool MainWindow::eventFilter(QObject* watched, QEvent* event) {
    return QMainWindow::eventFilter(watched, event);
}
void MainWindow::ConnectMenuEvents() {
    const auto connect_menu = [&]<typename Fn>(QAction* action, const Fn& event_fn) {
        connect(action, &QAction::triggered, this, event_fn);
        // Add actions to this window so that hiding menus in fullscreen won't disable them
        addAction(action);
        // Add actions to the render window so that they work outside of single window mode
        render_window->addAction(action);
    };

    // File
    connect_menu(ui->action_Load_File, &MainWindow::OnMenuLoadFile);
    connect_menu(ui->action_Load_Folder, &MainWindow::OnMenuLoadFolder);
    connect_menu(ui->action_Install_File_NAND, &MainWindow::OnMenuInstallToNAND);
    connect_menu(ui->action_Exit, &QMainWindow::close);
    connect_menu(ui->action_Load_Amiibo, &MainWindow::OnLoadAmiibo);

    // Emulation
    connect_menu(ui->action_Pause, &MainWindow::OnPauseContinueGame);
    connect_menu(ui->action_Stop, &MainWindow::OnStopGame);
    connect_menu(ui->action_Open_Mods_Page, &MainWindow::OnOpenModsPage);
    connect_menu(ui->action_Open_Quickstart_Guide, &MainWindow::OnOpenQuickstartGuide);
    connect_menu(ui->action_Open_FAQ, &MainWindow::OnOpenFAQ);
    connect_menu(ui->action_Restart, &MainWindow::OnRestartGame);
    connect_menu(ui->action_Configure, &MainWindow::OnConfigure);
    connect_menu(ui->action_Configure_Current_Game, &MainWindow::OnConfigurePerGame);
    connect_menu(ui->action_Mod_Manager, &MainWindow::OnModManagerDialog);
    connect_menu(ui->action_Cheats, &MainWindow::OnCheatsDialog);
    connect_menu(ui->action_Nand_Manager, &MainWindow::OnNandManagerDialog);

    // View
    connect_menu(ui->action_Fullscreen, &MainWindow::ToggleFullscreen);
    connect_menu(ui->action_Single_Window_Mode, &MainWindow::ToggleWindowMode);
    connect(ui->action_Enable_Overlay_Applet, &QAction::triggered, this, [this](bool checked) {
        Settings::values.enable_overlay.SetValue(checked);
        if (config) {
            config->SaveAllValues();
        }
        statusBar()->showMessage(
            checked
                ? StormLang(QStringLiteral("Отображение апплета оверлея включено"), QStringLiteral("Overlay applet display enabled"),
                            QStringLiteral("Overlay-Applet-Anzeige aktiviert"), QStringLiteral("Affichage de l'applet de superposition activé"),
                            QStringLiteral("已启用叠加层小程序显示"), QStringLiteral("オーバーレイアプレット表示を有効にしました"))
                : StormLang(QStringLiteral("Отображение апплета оверлея отключено"), QStringLiteral("Overlay applet display disabled"),
                            QStringLiteral("Overlay-Applet-Anzeige deaktiviert"), QStringLiteral("Affichage de l'applet de superposition désactivé"),
                            QStringLiteral("已禁用叠加层小程序显示"), QStringLiteral("オーバーレイアプレット表示を無効にしました")),
            3500);
    });
    connect_menu(ui->action_Show_Filter_Bar, &MainWindow::OnToggleFilterBar);
    connect_menu(ui->action_Show_Status_Bar, &MainWindow::OnToggleStatusBar);
    connect_menu(ui->action_Show_Performance_Overlay, &MainWindow::OnTogglePerfOverlay);

    connect_menu(ui->action_Reset_Window_Size_720, &MainWindow::ResetWindowSize720);
    connect_menu(ui->action_Reset_Window_Size_900, &MainWindow::ResetWindowSize900);
    connect_menu(ui->action_Reset_Window_Size_1080, &MainWindow::ResetWindowSize1080);
    ui->menu_Reset_Window_Size->addActions({ui->action_Reset_Window_Size_720,
                                            ui->action_Reset_Window_Size_900,
                                            ui->action_Reset_Window_Size_1080});

    connect_menu(ui->action_Grid_View, &MainWindow::SetGridView);
    connect_menu(ui->action_Tree_View, &MainWindow::SetTreeView);
    connect_menu(ui->action_Carousel_View, &MainWindow::SetCarouselView);

    game_size_actions = new QActionGroup(this);
    game_size_actions->setExclusive(true);

    for (size_t i = 0; i < default_game_icon_sizes.size(); i++) {
        const auto current_size = UISettings::values.game_icon_size.GetValue();
        const auto size = default_game_icon_sizes[i].first;
        QAction* action = ui->menuGame_Icon_Size->addAction(GetTranslatedGameIconSize(i));
        action->setCheckable(true);

        if (current_size == size)
            action->setChecked(true);

        game_size_actions->addAction(action);

        connect(action, &QAction::triggered, this, [this, size](bool checked) {
            if (checked) {
                UISettings::values.game_icon_size.SetValue(size);
                CheckIconSize();

                game_list->RefreshVisuals();
            }
        });
    }

    CheckIconSize();

    ui->action_Show_Game_Name->setChecked(UISettings::values.show_game_name.GetValue());
    connect(ui->action_Show_Game_Name, &QAction::triggered, this, &MainWindow::ToggleShowGameName);

    // Multiplayer
    connect(ui->action_View_Lobby, &QAction::triggered, multiplayer_state,
            &MultiplayerState::OnViewLobby);
    connect(ui->action_Start_Room, &QAction::triggered, multiplayer_state,
            &MultiplayerState::OnCreateRoom);
    connect(ui->action_Leave_Room, &QAction::triggered, multiplayer_state,
            &MultiplayerState::OnCloseRoom);
    connect(ui->action_Connect_To_Room, &QAction::triggered, multiplayer_state,
            &MultiplayerState::OnDirectConnectToRoom);
    connect(ui->action_Show_Room, &QAction::triggered, multiplayer_state,
            &MultiplayerState::OnOpenNetworkRoom);
    connect(multiplayer_state, &MultiplayerState::SaveConfig, this, &MainWindow::OnSaveConfig);
    connect(multiplayer_state, &MultiplayerState::StatusButtonUpdated, this,
            &MainWindow::ScheduleStatusBarResponsiveUpdate);

    // Tools
    connect_menu(ui->action_Launch_PhotoViewer, [this] {
        LaunchFirmwareApplet(u64(Service::AM::AppletProgramId::PhotoViewer), std::nullopt);
    });
    connect_menu(ui->action_Launch_MiiEdit, [this] {
        LaunchFirmwareApplet(u64(Service::AM::AppletProgramId::MiiEdit), std::nullopt);
    });
    connect_menu(ui->action_Launch_Controller, [this] {
        LaunchFirmwareApplet(u64(Service::AM::AppletProgramId::Controller), std::nullopt);
    });
    connect_menu(ui->action_Launch_QLaunch, [this] {
        LaunchFirmwareApplet(u64(Service::AM::AppletProgramId::QLaunch), std::nullopt);
    });
    // Tools (cabinet)
    connect_menu(ui->action_Launch_Cabinet_Nickname_Owner, [this] {
        LaunchFirmwareApplet(u64(Service::AM::AppletProgramId::Cabinet),
                             {Service::NFP::CabinetMode::StartNicknameAndOwnerSettings});
    });
    connect_menu(ui->action_Launch_Cabinet_Eraser, [this] {
        LaunchFirmwareApplet(u64(Service::AM::AppletProgramId::Cabinet),
                             {Service::NFP::CabinetMode::StartGameDataEraser});
    });
    connect_menu(ui->action_Launch_Cabinet_Restorer, [this] {
        LaunchFirmwareApplet(u64(Service::AM::AppletProgramId::Cabinet),
                             {Service::NFP::CabinetMode::StartRestorer});
    });
    connect_menu(ui->action_Launch_Cabinet_Formatter, [this] {
        LaunchFirmwareApplet(u64(Service::AM::AppletProgramId::Cabinet),
                             {Service::NFP::CabinetMode::StartFormatter});
    });
    connect_menu(ui->action_Amiibo_Online_Database, &MainWindow::OnAmiiboOnlineDatabase);

    connect_menu(ui->action_Desktop, &MainWindow::OnCreateHomeMenuDesktopShortcut);
    connect_menu(ui->action_Application_Menu, &MainWindow::OnCreateHomeMenuApplicationMenuShortcut);
    connect_menu(ui->action_Capture_Screenshot, &MainWindow::OnCaptureScreenshot);
    connect_menu(ui->action_Translate_Screen, &MainWindow::OnTranslateScreen);

    // TAS
    connect_menu(ui->action_TAS_Start, &MainWindow::OnTasStartStop);
    connect_menu(ui->action_TAS_Record, &MainWindow::OnTasRecord);
    connect_menu(ui->action_TAS_Reset, &MainWindow::OnTasReset);
    connect_menu(ui->action_Configure_Tas, &MainWindow::OnConfigureTas);

    // Help
    connect_menu(ui->action_Root_Data_Folder, &MainWindow::OnOpenRootDataFolder);
    connect_menu(ui->action_NAND_Folder, &MainWindow::OnOpenNANDFolder);
    connect_menu(ui->action_SDMC_Folder, &MainWindow::OnOpenSDMCFolder);
    connect_menu(ui->action_Mod_Folder, &MainWindow::OnOpenModFolder);
    connect_menu(ui->action_Log_Folder, &MainWindow::OnOpenLogFolder);

    connect_menu(ui->action_Verify_installed_contents, &MainWindow::OnVerifyInstalledContents);
    connect_menu(ui->action_Firmware_Online, &MainWindow::OnInstallFirmwareOnline);
    connect_menu(ui->action_Firmware_From_Folder, &MainWindow::OnInstallFirmware);
    connect_menu(ui->action_Firmware_From_ZIP, &MainWindow::OnInstallFirmwareFromZIP);
    connect_menu(ui->action_Install_Keys_Online, &MainWindow::OnInstallKeysOnline);
    connect_menu(ui->action_Install_Keys_From_ZIP, &MainWindow::OnInstallKeysFromZIP);
    connect_menu(ui->action_Install_Keys, &MainWindow::OnInstallDecryptionKeys);
    connect_menu(ui->action_Check_Updates, [this] { OnCheckUpdates(true); });
    connect_menu(ui->action_About, &MainWindow::OnAbout);
    connect_menu(ui->action_Eden_Dependencies, &MainWindow::OnEdenDependencies);
    connect_menu(ui->action_Data_Manager, &MainWindow::OnDataDialog);

    if (storm_games_world_action) {
        connect_menu(storm_games_world_action, &MainWindow::OnOpenStormGamesWorld);
    }
    if (storm_save_sync_action) {
        connect_menu(storm_save_sync_action, [this] { OnOpenStormSaveSync(0); });
    }
    if (log_viewer_action) {
        connect_menu(log_viewer_action, &MainWindow::OnOpenLogViewer);
    }
    if (post_processing_action) {
        connect_menu(post_processing_action, &MainWindow::OnOpenPostProcessingDialog);
    }
    if (flush_memory_action) {
        connect_menu(flush_memory_action, &MainWindow::OnFlushMemoryCaches);
    }
}

void MainWindow::UpdateMenuState() {
    const bool is_paused = QtCommon::emu_thread == nullptr || !QtCommon::emu_thread->IsRunning();
    if (emulation_running) {
        if (is_paused) {
            SetMouseCaptureState(false, false);
        } else if (Settings::IsAnyMouseModeActive() && render_window &&
                   !render_window->IsMouseCaptured() && !render_window->IsUserReleasedCapture() &&
                   render_window->isActiveWindow() && !QApplication::activePopupWidget() &&
                   !QApplication::activeModalWidget()) {
            SetMouseCaptureState(true, false);
        }
    }
    const bool is_firmware_available = CheckFirmwarePresence();

    const std::array running_actions{
        ui->action_Stop,
        ui->action_Restart,
        ui->action_Configure_Current_Game,
        ui->action_Load_Amiibo,
        ui->action_Pause,
    };

    const std::array applet_actions{
        ui->action_Launch_PhotoViewer,       ui->action_Launch_Cabinet_Nickname_Owner,
        ui->action_Launch_Cabinet_Eraser,    ui->action_Launch_Cabinet_Restorer,
        ui->action_Launch_Cabinet_Formatter, ui->action_Launch_MiiEdit,
        ui->action_Launch_QLaunch,           ui->action_Launch_Controller};

    for (QAction* action : running_actions) {
        action->setEnabled(emulation_running);
    }

    // Lock destructive / NAND / shader / profile / firmware / sync actions while emulation is running
    if (ui->menuInstall_Firmware) ui->menuInstall_Firmware->setEnabled(!emulation_running);
    ui->action_Firmware_Online->setEnabled(!emulation_running);
    ui->action_Firmware_From_Folder->setEnabled(!emulation_running);
    ui->action_Firmware_From_ZIP->setEnabled(!emulation_running);
    ui->menuInstall_Keys->setEnabled(!emulation_running);
    ui->action_Install_Keys_Online->setEnabled(!emulation_running);
    ui->action_Install_Keys_From_ZIP->setEnabled(!emulation_running);
    ui->action_Install_Keys->setEnabled(!emulation_running);
    if (ui->action_Install_File_NAND) ui->action_Install_File_NAND->setEnabled(!emulation_running);
    if (ui->action_Verify_installed_contents) ui->action_Verify_installed_contents->setEnabled(!emulation_running);
    if (ui->action_Data_Manager) ui->action_Data_Manager->setEnabled(!emulation_running);
    if (ui->action_Nand_Manager) ui->action_Nand_Manager->setEnabled(!emulation_running);
    if (clear_shader_cache_action) clear_shader_cache_action->setEnabled(!emulation_running);
    if (flush_memory_action) flush_memory_action->setEnabled(emulation_running);
    if (user_profiles_action) user_profiles_action->setEnabled(!emulation_running);
    if (storm_save_sync_action) storm_save_sync_action->setEnabled(!emulation_running);

    if (ui->menu_Applets) ui->menu_Applets->setEnabled(is_firmware_available && !emulation_running);
    if (ui->menu_cabinet_applet) ui->menu_cabinet_applet->setEnabled(is_firmware_available && !emulation_running);

    for (QAction* action : applet_actions) {
        action->setEnabled(is_firmware_available && !emulation_running);
    }

    // Quick Save / Load slots require an active game; Save State Manager remains available offline
    if (quick_save_action) quick_save_action->setEnabled(emulation_running);
    if (quick_load_action) quick_load_action->setEnabled(emulation_running);
    if (save_state_slots_menu) save_state_slots_menu->setEnabled(emulation_running);
    if (load_state_slots_menu) load_state_slots_menu->setEnabled(emulation_running);

    ui->action_Capture_Screenshot->setEnabled(emulation_running && !is_paused);

    if (emulation_running && is_paused) {
        ui->action_Pause->setText(tr("&Continue"));
        ui->action_Pause->setIcon(CreateVectorMenuIcon(QStringLiteral("play"), QColor(QStringLiteral("#34D399"))));
    } else {
        ui->action_Pause->setText(tr("&Pause"));
        ui->action_Pause->setIcon(CreateVectorMenuIcon(QStringLiteral("pause"), QColor(QStringLiteral("#FBBF24"))));
    }

    multiplayer_state->UpdateNotificationStatus();
}

void MainWindow::SetupPrepareForSleep() {
#ifdef __unix__
    if (auto bus = QDBusConnection::systemBus(); bus.isConnected()) {
        // See https://github.com/ConsoleKit2/ConsoleKit2/issues/150
#ifdef __linux__
        const auto dbus_logind_service = QStringLiteral("org.freedesktop.login1");
        const auto dbus_logind_path = QStringLiteral("/org/freedesktop/login1");
        const auto dbus_logind_manager_if = QStringLiteral("org.freedesktop.login1.Manager");
#else
        const auto dbus_logind_service = QStringLiteral("org.freedesktop.ConsoleKit");
        const auto dbus_logind_path = QStringLiteral("/org/freedesktop/ConsoleKit/Manager");
        const auto dbus_logind_manager_if = QStringLiteral("org.freedesktop.ConsoleKit.Manager");
#endif
        const bool success = bus.connect(dbus_logind_service, dbus_logind_path,
                                         dbus_logind_manager_if, QStringLiteral("PrepareForSleep"),
                                         QStringLiteral("b"), this, SLOT(OnPrepareForSleep(bool)));
        if (!success)
            LOG_WARNING(Frontend, "Couldn't register PrepareForSleep signal");
    } else {
        LOG_WARNING(Frontend, "QDBusConnection system bus is not connected");
    }
#endif // __unix__
}

void MainWindow::OnPrepareForSleep(bool prepare_sleep) {
    if (QtCommon::emu_thread == nullptr)
        return;

    if (prepare_sleep) {
        if (QtCommon::emu_thread->IsRunning()) {
            auto_paused = true;
            OnPauseGame();
        }
    } else {
        if (!QtCommon::emu_thread->IsRunning() && auto_paused) {
            auto_paused = false;
            OnStartGame();
        }
    }
}

#ifdef __unix__
std::array<int, 3> MainWindow::sig_interrupt_fds{0, 0, 0};

void MainWindow::SetupSigInterrupts() {
    if (sig_interrupt_fds[2] == 1) {
        return;
    }
    socketpair(AF_UNIX, SOCK_STREAM, 0, sig_interrupt_fds.data());
    sig_interrupt_fds[2] = 1;

    struct sigaction sa;
    sa.sa_handler = &MainWindow::HandleSigInterrupt;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_RESETHAND;
    sigaction(SIGINT, &sa, nullptr);
    sigaction(SIGTERM, &sa, nullptr);

    sig_interrupt_notifier = new QSocketNotifier(sig_interrupt_fds[1], QSocketNotifier::Read, this);
    connect(sig_interrupt_notifier, &QSocketNotifier::activated, this,
            &MainWindow::OnSigInterruptNotifierActivated);
    connect(this, &MainWindow::SigInterrupt, this, &MainWindow::close);
}

void MainWindow::HandleSigInterrupt(int sig) {
    if (sig == SIGINT) {
        _exit(1);
    }

    // Calling into Qt directly from a signal handler is not safe,
    // so wake up a QSocketNotifier with this hacky write call instead.
    char a = 1;
    int ret = write(sig_interrupt_fds[0], &a, sizeof(a));
    (void)ret;
}

void MainWindow::OnSigInterruptNotifierActivated() {
    sig_interrupt_notifier->setEnabled(false);

    char a;
    int ret = read(sig_interrupt_fds[1], &a, sizeof(a));
    (void)ret;

    sig_interrupt_notifier->setEnabled(true);

    emit SigInterrupt();
}
#endif // __unix__

void MainWindow::PreventOSSleep() {
#ifdef _WIN32
    SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED);
#else
    SDL_DisableScreenSaver();
#endif
}

void MainWindow::AllowOSSleep() {
#ifdef _WIN32
    SetThreadExecutionState(ES_CONTINUOUS);
#else
    SDL_EnableScreenSaver();
#endif
}

bool MainWindow::LoadROM(const QString& filename, Service::AM::FrontendAppletParameters params) {
    EnsureHIDInitialized();
    // Shutdown previous session if the emu thread is still active...
    if (QtCommon::emu_thread != nullptr)
        ShutdownGame();

    if (!render_window->InitRenderTarget())
        return false;

    QtCommon::system->SetFilesystem(QtCommon::vfs);

    if (params.launch_type == Service::AM::LaunchType::FrontendInitiated)
        QtCommon::system->GetUserChannel().clear();

    QtCommon::system->SetFrontendAppletSet({
        std::make_unique<QtAmiiboSettings>(*this), // Amiibo Settings
        (UISettings::values.controller_applet_disabled.GetValue() == true)
            ? nullptr
            : std::make_unique<QtControllerSelector>(*this), // Controller Selector
        std::make_unique<QtErrorDisplay>(*this),             // Error Display
        nullptr,                                             // Mii Editor
        nullptr,                                             // Parental Controls
        nullptr,                                             // Photo Viewer
        std::make_unique<QtProfileSelector>(*this),          // Profile Selector
        std::make_unique<QtSoftwareKeyboard>(*this),         // Software Keyboard
        std::make_unique<QtWebBrowser>(*this),               // Web Browser
        nullptr,                                             // Net Connect
    });

    /** firmware check */

    if (!QtCommon::Content::CheckGameFirmware(params.program_id))
        return false;

    /** Exec */
    const Core::SystemResultStatus result{
        QtCommon::system->Load(*render_window, filename.toStdString(), params)};

    const auto drd_callout = (UISettings::values.callout_flags.GetValue() &
                              static_cast<u32>(CalloutFlag::DRDDeprecation)) == 0;

    if (result == Core::SystemResultStatus::Success &&
        QtCommon::system->GetAppLoader().GetFileType() ==
            Loader::FileType::DeconstructedRomDirectory &&
        drd_callout) {
        UISettings::values.callout_flags = UISettings::values.callout_flags.GetValue() |
                                           static_cast<u32>(CalloutFlag::DRDDeprecation);
        QMessageBox::warning(
            this, tr("Warning: Outdated Game Format"),
            tr("You are using the deconstructed ROM directory format for this game, which is an "
               "outdated format that has been superseded by others such as NCA, NAX, XCI, or "
               "NSP. Deconstructed ROM directories lack icons, metadata, and update "
               "support.<br>For an explanation of the various Switch formats STORM SWITCH supports, "
               "out our user handbook. This message will not be shown again."));
    }

    if (result != Core::SystemResultStatus::Success) {
        const std::string load_detail = Core::GetLastLoadError();
        const QString detail_html =
            load_detail.empty()
                ? QString()
                : QStringLiteral("<br><br><b>") + tr("Причина:") + QStringLiteral("</b> ") +
                      QString::fromStdString(load_detail).toHtmlEscaped();
        switch (result) {
        case Core::SystemResultStatus::ErrorGetLoader:
            LOG_CRITICAL(Frontend, "Failed to obtain loader for {}! {}", filename.toStdString(),
                         load_detail);
            QMessageBox::critical(this, tr("Ошибка при загрузке игры!"),
                                  tr("Формат файла игры не поддерживается.") + detail_html);
            break;
        case Core::SystemResultStatus::ErrorVideoCore:
            QMessageBox::critical(
                this, tr("Ошибка инициализации видеоядра."),
                tr("STORM SWITCH столкнулся с ошибкой при запуске видеоядра GPU. "
                   "Обычно это вызвано устаревшими драйверами видеокарты. "
                   "Пожалуйста, обновите графические драйверы."));
            break;
        default:
            if (result > Core::SystemResultStatus::ErrorLoader) {
                const u16 loader_id = static_cast<u16>(Core::SystemResultStatus::ErrorLoader);
                const u16 error_id = static_cast<u16>(result) - loader_id;
                const std::string error_code = fmt::format("({:04X}-{:04X})", loader_id, error_id);
                LOG_CRITICAL(Frontend, "Failed to load ROM! {} {}", error_code, load_detail);

                const auto title =
                    tr("Ошибка при загрузке игры! %1", "%1 signifies a numeric error code.")
                        .arg(QString::fromStdString(error_code));
                const auto description =
                    tr("%1<br><br>Пожалуйста, проверьте наличие свежих ключей prod.keys или пересоздайте дамп файла игры.",
                       "%1 signifies an error string.")
                        .arg(QString::fromStdString(
                            GetResultStatusString(static_cast<Loader::ResultStatus>(error_id)))) +
                    detail_html;

                QMessageBox::critical(this, title, description);
            } else {
                QMessageBox::critical(
                    this, tr("Ошибка при загрузке игры!"),
                    tr("Произошла неизвестная ошибка при запуске. Подробности смотрите в логе.") +
                        detail_html);
            }
            break;
        }
        return false;
    }
    current_game_path = filename;

    return true;
}

bool MainWindow::SelectAndSetCurrentUser(
    const Core::Frontend::ProfileSelectParameters& parameters) {
    QtProfileSelectionDialog dialog(*QtCommon::system, this, parameters);
    dialog.setWindowFlags(Qt::Dialog | Qt::CustomizeWindowHint | Qt::WindowTitleHint |
                          Qt::WindowSystemMenuHint | Qt::WindowCloseButtonHint);
    dialog.setWindowModality(Qt::WindowModal);

    if (dialog.exec() == QDialog::Rejected) {
        return false;
    }

    Settings::values.current_user = dialog.GetIndex();
    return true;
}

