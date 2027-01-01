// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "storm_switch/common/storm_icons.h"
#include "storm_switch/main_window_internal.h"

// We're going to return the screen that the given window has the most pixels on
static QScreen* GuessCurrentScreen(QWidget* window) {
    const QList<QScreen*> screens = QGuiApplication::screens();
    return *std::max_element(
        screens.cbegin(), screens.cend(), [window](const QScreen* left, const QScreen* right) {
            const QSize left_size = left->geometry().intersected(window->geometry()).size();
            const QSize right_size = right->geometry().intersected(window->geometry()).size();
            return (left_size.height() * left_size.width()) <
                   (right_size.height() * right_size.width());
        });
}

bool MainWindow::UsingExclusiveFullscreen() {
    return Settings::values.fullscreen_mode.GetValue() == Settings::FullscreenMode::Exclusive ||
           QGuiApplication::platformName() == QStringLiteral("wayland") ||
           QGuiApplication::platformName() == QStringLiteral("wayland-egl");
}

void MainWindow::ShowFullscreen() {
    const auto show_fullscreen = [this](QWidget* window) {
        if (UsingExclusiveFullscreen()) {
            window->showFullScreen();
            return;
        }
        window->hide();
        window->setWindowFlags(window->windowFlags() | Qt::FramelessWindowHint);
        const auto screen_geometry = GuessCurrentScreen(window)->geometry();
        window->setGeometry(screen_geometry.x(), screen_geometry.y(), screen_geometry.width(),
                            screen_geometry.height() + 1);
        window->raise();
        window->showNormal();
    };

    if (ui->action_Single_Window_Mode->isChecked()) {
        UISettings::values.geometry = saveGeometry();

        ui->menubar->hide();
        statusBar()->hide();

        show_fullscreen(this);
    } else {
        UISettings::values.renderwindow_geometry = render_window->saveGeometry();
        show_fullscreen(render_window);
    }
}

void MainWindow::HideFullscreen() {
    if (ui->action_Single_Window_Mode->isChecked()) {
        if (UsingExclusiveFullscreen()) {
            showNormal();
            restoreGeometry(UISettings::values.geometry);
        } else {
            hide();
            setWindowFlags(windowFlags() & ~Qt::FramelessWindowHint);
            restoreGeometry(UISettings::values.geometry);
            raise();
            show();
        }

        statusBar()->setVisible(ui->action_Show_Status_Bar->isChecked());
        ui->menubar->show();
    } else {
        if (UsingExclusiveFullscreen()) {
            render_window->showNormal();
            render_window->restoreGeometry(UISettings::values.renderwindow_geometry);
        } else {
            render_window->hide();
            render_window->setWindowFlags(windowFlags() & ~Qt::FramelessWindowHint);
            render_window->restoreGeometry(UISettings::values.renderwindow_geometry);
            render_window->raise();
            render_window->show();
        }
    }
}

void MainWindow::ToggleWindowMode() {
    const bool single_mode = ui->action_Single_Window_Mode->isChecked();
    UISettings::values.single_window_mode.SetValue(single_mode);
    if (config) {
        config->SaveAllValues();
    }
    statusBar()->showMessage(
        single_mode
            ? StormLang(QStringLiteral("Режим одного окна включён"), QStringLiteral("Single window mode enabled"),
                        QStringLiteral("Einzelfenster-Modus aktiviert"), QStringLiteral("Mode fenêtre unique activé"),
                        QStringLiteral("已启用单窗口模式"), QStringLiteral("シングルウィンドウモードを有効にしました"))
            : StormLang(QStringLiteral("Режим отдельного окна игры включён"), QStringLiteral("Separate game window mode enabled"),
                        QStringLiteral("Separates Spielfenster aktiviert"), QStringLiteral("Mode fenêtre de jeu séparée activé"),
                        QStringLiteral("已启用独立游戏窗口模式"), QStringLiteral("別ウィンドウモードを有効にしました")),
        3500);
    if (single_mode) {
        // Render in the main window...
        render_window->BackupGeometry();
        ui->horizontalLayout->addWidget(render_window);
        render_window->setFocusPolicy(Qt::StrongFocus);
        if (emulation_running) {
            render_window->setVisible(true);
            render_window->setFocus();
            game_list->hide();
        }

    } else {
        // Render in a separate window...
        ui->horizontalLayout->removeWidget(render_window);
        render_window->setParent(nullptr);
        render_window->setFocusPolicy(Qt::StrongFocus);
        if (emulation_running) {
            render_window->setVisible(true);
            render_window->RestoreGeometry();
            render_window->setFocus();
            game_list->show();
        }
    }
}

void MainWindow::ResetWindowSize(u32 width, u32 height) {
    const auto aspect_ratio = Layout::EmulationAspectRatio(Settings::values.aspect_ratio.GetValue(),
                                                           float(height) / width);
    if (!ui->action_Single_Window_Mode->isChecked()) {
        render_window->resize(height / aspect_ratio, height);
    } else {
        const bool show_status_bar = ui->action_Show_Status_Bar->isChecked();
        const auto status_bar_height = show_status_bar ? statusBar()->height() : 0;
        resize(height / aspect_ratio, height + menuBar()->height() + status_bar_height);
    }
}

void MainWindow::ResetWindowSize720() {
    ResetWindowSize(Layout::ScreenUndocked::Width, Layout::ScreenUndocked::Height);
}

void MainWindow::ResetWindowSize900() {
    ResetWindowSize(1600U, 900U);
}

void MainWindow::ResetWindowSize1080() {
    ResetWindowSize(Layout::ScreenDocked::Width, Layout::ScreenDocked::Height);
}

void MainWindow::SetGameListMode(Settings::GameListMode mode) {
    ui->action_Grid_View->setChecked(mode == Settings::GameListMode::GridView);
    ui->action_Tree_View->setChecked(mode == Settings::GameListMode::TreeView);
    ui->action_Carousel_View->setChecked(mode == Settings::GameListMode::CarouselView);

    UISettings::values.game_list_mode = mode;
    ui->action_Show_Game_Name->setEnabled(mode != Settings::GameListMode::TreeView);

    CheckIconSize();
    game_list->ResetViewMode();
}

void MainWindow::SetGridView() {
    SetGameListMode(Settings::GameListMode::GridView);
}

void MainWindow::SetTreeView() {
    SetGameListMode(Settings::GameListMode::TreeView);
}

void MainWindow::SetCarouselView() {
    SetGameListMode(Settings::GameListMode::CarouselView);
}

void MainWindow::CheckIconSize() {
    // When in grid/carousel view mode, with text off
    // there is no point in having icons turned off
    auto actions = game_size_actions->actions();
    if (UISettings::values.game_list_mode.GetValue() != Settings::GameListMode::TreeView &&
        !UISettings::values.show_game_name.GetValue()) {
        u32 newSize = UISettings::values.game_icon_size.GetValue();
        if (newSize == 0) {
            newSize = 64;
            UISettings::values.game_icon_size.SetValue(newSize);
        }

        // Then disable the "none" action and update that menu.
        for (size_t i = 0; i < default_game_icon_sizes.size(); i++) {
            const auto current_size = newSize;
            const auto size = default_game_icon_sizes[i].first;
            if (current_size == size)
                actions.at(i)->setChecked(true);
        }

        // Update this if you add anything before None.
        actions.at(0)->setEnabled(false);
    } else {
        actions.at(0)->setEnabled(true);
    }
}

void MainWindow::ToggleShowGameName() {
    auto& setting = UISettings::values.show_game_name;
    const bool newValue = !setting.GetValue();
    ui->action_Show_Game_Name->setChecked(newValue);
    setting.SetValue(newValue);

    CheckIconSize();

    game_list->RefreshVisuals();
}

void MainWindow::OnConfigure() {
    const auto old_theme = UISettings::values.theme;
    const auto old_ui_design = UISettings::values.ui_design.GetValue();
    const auto old_accent = UISettings::values.accent_color.GetValue();
    const auto old_ui_font = UISettings::values.ui_font.GetValue();
    const int old_icon_pack = UISettings::values.icon_pack.GetValue();
    const bool old_discord_presence = UISettings::values.enable_discord_presence.GetValue();
    const auto old_language_index = Settings::values.language_index.GetValue();
    const bool old_gamemode = UISettings::values.enable_gamemode.GetValue();
#ifdef __unix__
    const bool old_force_x11 = UISettings::values.gui_force_x11.GetValue();
#endif

    const bool had_active_session_backup = m_session_backup.is_active;
    const bool had_active_autofix = Core::GameFixDatabase::AreFixesEnabled();
    if (had_active_session_backup) {
        Settings::RestoreGlobalState(false);
        m_session_backup.Restore(!emulation_running);
    } else if (!emulation_running) {
        Settings::RestoreGlobalState(false);
    }
    Settings::SetConfiguringGlobal(true);

    auto reapply_running_session_overrides = [this, had_active_session_backup, had_active_autofix]() {
        if (!had_active_session_backup && !emulation_running) {
            Settings::SetConfiguringGlobal(true);
            return;
        }
        Settings::SetConfiguringGlobal(false);
        m_session_backup.is_active = false;
        m_session_backup.Capture();
        std::string per_game_cfg;
        if (GetActivePerGameConfigName(current_game_path, last_filename_booted, per_game_cfg)) {
            QtConfig per_game_config(per_game_cfg, Config::ConfigType::PerGameConfig);
        }
        if (had_active_autofix && m_current_addons_title_id != 0) {
            Core::GameFixDatabase::SetFixesEnabled(true);
            s_autofix_snapshot.Snapshot();
            Core::GameFixDatabase::ApplyProfileDirectly(m_current_addons_title_id, m_current_addons_game_path);
        }
        if (QtCommon::system) {
            QtCommon::system->HIDCore().ReloadInputDevices();
            if (QtCommon::system->IsPoweredOn()) {
                QtCommon::system->ApplySettings();
            }
        }
        if (render_window) {
            if (!Settings::IsAnyMouseModeActive()) {
                SetMouseCaptureState(false, false);
                render_window->SetHoverEnabled(false);
            } else {
                render_window->SetHoverEnabled(true);
            }
        }
        UpdateStatusButtons();
    };

    EnsureVkDeviceRecordsPopulated(vk_device_records, this->window()->windowHandle());
    auto configure_dialog = std::make_unique<ConfigureDialog>(
        this, hotkey_registry, input_subsystem.get(), vk_device_records, *QtCommon::system,
        !multiplayer_state->IsHostingPublicRoom());
    connect(configure_dialog.get(), &ConfigureDialog::LanguageChanged, this,
            &MainWindow::OnLanguageChanged);
    // Defer UpdateUITheme until ConfigureDialog closes (<15ms live preview in modal dialog)
    connect(configure_dialog.get(), &ConfigureDialog::ExternalContentDirsChanged, this,
            &MainWindow::OnGameListRefresh);
    connect(configure_dialog.get(), &ConfigureDialog::ConfigurationApplied, this, [this]() {
        if (config) {
            config->SaveAllValues();
        }
        UpdateUITheme();
        UpdateStatusButtons();
        if (QtCommon::system && QtCommon::system->IsPoweredOn()) {
            QtCommon::system->GPU().RefreshPresent();
        }
    });

    const auto result = configure_dialog->exec();
    if (result != QDialog::Accepted && !UISettings::values.configuration_applied &&
        !UISettings::values.reset_to_defaults) {
        bool theme_changed = false;
        if (UISettings::values.theme != old_theme) {
            UISettings::values.theme = old_theme;
            theme_changed = true;
        }
        if (UISettings::values.ui_design.GetValue() != old_ui_design) {
            UISettings::values.ui_design = old_ui_design;
            theme_changed = true;
        }
        if (UISettings::values.accent_color.GetValue() != old_accent) {
            UISettings::values.accent_color = old_accent;
            theme_changed = true;
        }
        if (UISettings::values.ui_font.GetValue() != old_ui_font) {
            UISettings::values.ui_font = old_ui_font;
            theme_changed = true;
        }
        if (UISettings::values.icon_pack.GetValue() != old_icon_pack) {
            UISettings::values.icon_pack.SetValue(old_icon_pack);
            StormIcons::ClearCache();
            theme_changed = true;
        }
        configure_dialog.reset();
        if (theme_changed) {
            UpdateUITheme();
            SetupMenuIcons();
        }
        reapply_running_session_overrides();
        return;
    } else if (result == QDialog::Accepted) {
        // Only apply new changes if user hit Okay
        // This is here to avoid applying changes if the user hit Apply, made some changes, then hit
        // Cancel
        configure_dialog->ApplyConfiguration();
        configure_dialog.reset();

        config->SaveAllValues();
        if (QtCommon::system && QtCommon::system->IsPoweredOn()) {
            QtCommon::system->GPU().RefreshPresent();
        }
        reapply_running_session_overrides();
        UpdateStatusButtons();
    } else if (UISettings::values.configuration_applied) {
        configure_dialog.reset();
        // Configuration was already saved during ConfigurationApplied
        reapply_running_session_overrides();
        UpdateStatusButtons();
    } else if (UISettings::values.reset_to_defaults) {
        configure_dialog.reset();
        LOG_INFO(Frontend, "Resetting all settings to defaults");
        if (!Common::FS::RemoveFile(config->GetConfigFilePath())) {
            LOG_WARNING(Frontend, "Failed to remove configuration file");
        }
        if (!Common::FS::RemoveDirContentsRecursively(
                Common::FS::GetEdenPath(Common::FS::EdenPath::ConfigDir) / "custom")) {
            LOG_WARNING(Frontend, "Failed to remove custom configuration files");
        }
        GameCoverLoader::Instance().Clear();
        QtCommon::Game::ResetMetadata(false);


        // Explicitly save the game directories, since reinitializing config does not explicitly do

        // so.

        QVector<UISettings::GameDir> old_game_dirs = std::move(UISettings::values.game_dirs);

        QVector<u64> old_favorited_ids = std::move(UISettings::values.favorited_ids);


        {
            std::scoped_lock disabled_lock{Settings::disabled_addons_mutex};
            Settings::values.disabled_addons.clear();
        }

        config = std::make_unique<QtConfig>();
        UISettings::values.reset_to_defaults = false;

        UISettings::values.game_dirs = std::move(old_game_dirs);
        UISettings::values.favorited_ids = std::move(old_favorited_ids);

        InitializeRecentFileMenuActions();

        SetDefaultUIGeometry();
        RestoreUIState();
    }
    InitializeHotkeys();

    if (UISettings::values.theme != old_theme ||
        UISettings::values.ui_design.GetValue() != old_ui_design ||
        UISettings::values.accent_color.GetValue() != old_accent ||
        UISettings::values.ui_font.GetValue() != old_ui_font) {
        UpdateUITheme();
    }
    if (UISettings::values.enable_discord_presence.GetValue() != old_discord_presence) {
        SetDiscordEnabled(UISettings::values.enable_discord_presence.GetValue());
    }
    if (UISettings::values.enable_gamemode.GetValue() != old_gamemode) {
    SetGamemodeEnabled(UISettings::values.enable_gamemode.GetValue());
    }
#ifdef __unix__
    if (UISettings::values.gui_force_x11.GetValue() != old_force_x11) {
        GraphicsBackend::SetForceX11(UISettings::values.gui_force_x11.GetValue());
    }
#endif

    if (!multiplayer_state->IsHostingPublicRoom()) {
        multiplayer_state->UpdateCredentials();
    }

    emit UpdateThemedIcons();

    const auto reload = UISettings::values.is_game_list_reload_pending.exchange(false);
    if (reload || Settings::values.language_index.GetValue() != old_language_index) {
        game_list->SchedulePopulateAsync();
    }

    UISettings::values.configuration_applied = false;

    if (!emulation_running && !m_session_backup.is_active) {
        config->SaveAllValues();
    }
    UpdateStatusButtons();

    const bool auto_hide_after_cfg =
        emulation_running && !Settings::IsAnyMouseModeActive() && UISettings::values.hide_mouse &&
        isFullScreen();
    if (render_window) {
        render_window->SetHoverEnabled((emulation_running && Settings::IsAnyMouseModeActive()) ||
                                       auto_hide_after_cfg);
        if (!Settings::IsAnyMouseModeActive()) {
            SetMouseCaptureState(false, false);
        }
    }
    if (auto_hide_after_cfg) {
        mouse_hide_timer.start();
    } else {
        mouse_hide_timer.stop();
    }

    // Restart camera config
    if (emulation_running) {
        render_window->FinalizeCamera();
    }

    if (!UISettings::values.has_broken_vulkan) {
        renderer_status_button->setEnabled(!emulation_running);
    }

    if (floating_translate_button) {
        floating_translate_button->SetVisibleState(UISettings::values.enable_floating_translate_button.GetValue() && emulation_running);
    }

    UpdateStatusButtons();
    controller_dialog->refreshConfiguration();
    QtCommon::system->ApplySettings();
}

void MainWindow::OnConfigureTas() {
    ConfigureTasDialog dialog(this);
    const auto result = dialog.exec();

    if (result != QDialog::Accepted && !UISettings::values.configuration_applied) {
        Settings::RestoreGlobalState(QtCommon::system->IsPoweredOn());
        return;
    } else if (result == QDialog::Accepted) {
        dialog.ApplyConfiguration();
        OnSaveConfig();
    }
}

void MainWindow::OnTasStartStop() {
    if (!emulation_running) {
        return;
    }

    // Disable system buttons to prevent TAS from executing a hotkey
    auto* controller =
        QtCommon::system->HIDCore().GetEmulatedController(Core::HID::NpadIdType::Player1);
    controller->ResetSystemButtons();

    input_subsystem->GetTas()->StartStop();
    OnTasStateChanged();
}

void MainWindow::OnTasRecord() {
    if (!emulation_running) {
        return;
    }
    if (is_tas_recording_dialog_active) {
        return;
    }

    // Disable system buttons to prevent TAS from recording a hotkey
    auto* controller =
        QtCommon::system->HIDCore().GetEmulatedController(Core::HID::NpadIdType::Player1);
    controller->ResetSystemButtons();

    const bool is_recording = input_subsystem->GetTas()->Record();
    if (!is_recording) {
        if (Settings::values.tas_show_recording_dialog.GetValue()) {
            is_tas_recording_dialog_active = true;

            bool answer = question(this, tr("TAS Recording"), tr("Overwrite file of player 1?"),
                                   QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);

            input_subsystem->GetTas()->SaveRecording(answer);
            is_tas_recording_dialog_active = false;
        } else {
            input_subsystem->GetTas()->SaveRecording(true);
        }
    }
    OnTasStateChanged();
}

void MainWindow::OnTasReset() {
    if (!emulation_running || !input_subsystem) {
        return;
    }
    input_subsystem->GetTas()->Reset();
}

void MainWindow::OnToggleDockedMode() {
    const bool is_docked = Settings::IsDockedMode();
    auto* player_1 =
        QtCommon::system->HIDCore().GetEmulatedController(Core::HID::NpadIdType::Player1);
    auto* handheld =
        QtCommon::system->HIDCore().GetEmulatedController(Core::HID::NpadIdType::Handheld);

    if (!is_docked && handheld->IsConnected()) {
        QMessageBox::warning(this, tr("Invalid config detected"),
                             tr("Handheld controller can't be used on docked mode. Pro "
                                "controller will be selected."));
        handheld->Disconnect();
        player_1->SetNpadStyleIndex(Core::HID::NpadStyleIndex::Fullkey);
        player_1->Connect();
        controller_dialog->refreshConfiguration();
    }

    const auto new_mode = is_docked ? Settings::ConsoleMode::Handheld
                                    : Settings::ConsoleMode::Docked;
    ApplyStatusBarSwitchableSetting(Settings::values.use_docked_mode, new_mode,
                                    m_session_backup, m_session_backup.use_docked_mode,
                                    current_game_path);
    ApplyDynamicSettingChange();
    UpdateDockedButton();
    UpdateResScaleText();
    OnDockedModeChanged(is_docked, !is_docked, *QtCommon::system);
    const bool now_docked = (new_mode == Settings::ConsoleMode::Docked);
    const QString dock_title = StormLang11(
        QStringLiteral("🖥️ РЕЖИМ КОНСОЛИ"),
        QStringLiteral("🖥️ CONSOLE MODE"),
        QStringLiteral("🖥️ KONSOLENMODUS"),
        QStringLiteral("🖥️ MODE CONSOLE"),
        QStringLiteral("🖥️ MODO DE CONSOLA"),
        QStringLiteral("🖥️ MODALITÀ CONSOLE"),
        QStringLiteral("🖥️ MODO DA CONSOLA"),
        QStringLiteral("🖥️ 主机模式"),
        QStringLiteral("🖥️ 本体モード"),
        QStringLiteral("🖥️ 콘솔 모드"),
        QStringLiteral("🖥️ وضع المنصة"));
    const QString dock_sub = now_docked
        ? StormLang11(
              QStringLiteral("Активирован стационарный режим (Docked - полная частота GPU)"),
              QStringLiteral("Docked Mode enabled (Full GPU clock and resolution)"),
              QStringLiteral("TV-Modus (Docked) aktiviert (Voller GPU-Takt)"),
              QStringLiteral("Mode station d'accueil (Docked) activé"),
              QStringLiteral("Modo acoplado (Docked) activado"),
              QStringLiteral("Modalità Docked attivata (Massima frequenza GPU)"),
              QStringLiteral("Modo Docked ativado (Frequência máxima da GPU)"),
              QStringLiteral("已切换至底座模式 (Docked - 完整 GPU 频率与分辨率)"),
              QStringLiteral("TVモード (Docked) を有効化しました"),
              QStringLiteral("독 모드 (Docked) 활성화됨"),
              QStringLiteral("تم تفعيل وضع القاعدة (Docked - السرعة الكاملة)"))
        : StormLang11(
              QStringLiteral("Активирован портативный режим (Handheld - энергосбережение)"),
              QStringLiteral("Handheld Mode enabled (Portable profile)"),
              QStringLiteral("Handheld-Modus aktiviert (Portables Profil)"),
              QStringLiteral("Mode portable (Handheld) activé"),
              QStringLiteral("Modo portátil (Handheld) activado"),
              QStringLiteral("Modalità portatile (Handheld) attivata"),
              QStringLiteral("Modo portátil (Handheld) ativado"),
              QStringLiteral("已切换至掌机模式 (Handheld - 便携配置)"),
              QStringLiteral("携帯モード (Handheld) を有効化しました"),
              QStringLiteral("휴대용 모드 (Handheld) 활성화됨"),
              QStringLiteral("تم تفعيل الوضع المحمول (Handheld)"));
    statusBar()->showMessage(dock_title + QStringLiteral(" - ") + dock_sub, 3500);
    if (in_game_notification) {
        in_game_notification->ShowNotification(dock_title, dock_sub, QColor(56, 189, 248), now_docked ? QStringLiteral("🖥️") : QStringLiteral("📱"), 2400);
    }
}

void MainWindow::OnToggleGpuAccuracy() {
    auto new_acc = Settings::values.gpu_accuracy.GetValue();
    switch (new_acc) {
    case Settings::GpuAccuracy::Low:
        new_acc = Settings::GpuAccuracy::Normal;
        break;
    case Settings::GpuAccuracy::Normal:
        new_acc = Settings::GpuAccuracy::High;
        break;
    case Settings::GpuAccuracy::High:
        new_acc = Settings::GpuAccuracy::Extreme;
        break;
    case Settings::GpuAccuracy::Extreme:
    default:
        new_acc = Settings::GpuAccuracy::Low;
        break;
    }

    ApplyStatusBarSwitchableSetting(Settings::values.gpu_accuracy, new_acc,
                                    m_session_backup, m_session_backup.gpu_accuracy,
                                    current_game_path);
    ApplyDynamicSettingChange();
    UpdateGPUAccuracyButton();
    const bool is_high = (new_acc == Settings::GpuAccuracy::High);
    const QString gpu_title = StormLang11(
        QStringLiteral("ТОЧНОСТЬ GPU"),
        QStringLiteral("GPU ACCURACY"),
        QStringLiteral("GPU-GENAUIGKEIT"),
        QStringLiteral("PRÉCISION GPU"),
        QStringLiteral("PRECISIÓN DE GPU"),
        QStringLiteral("PRECISIONE GPU"),
        QStringLiteral("PRECISÃO DA GPU"),
        QStringLiteral("GPU 精度"),
        QStringLiteral("GPU 精度"),
        QStringLiteral("GPU 정밀도"),
        QStringLiteral("دقة معالج الرسوميات"));
    const QString gpu_sub = is_high
        ? StormLang11(
              QStringLiteral("Высокая точность (High - точный рендеринг эффектов и буферов)"),
              QStringLiteral("High Accuracy (Accurate rendering of effects and buffers)"),
              QStringLiteral("Hohe Genauigkeit (Präzises Rendering von Effekten)"),
              QStringLiteral("Précision élevée (Rendu fidèle des effets et tampons)"),
              QStringLiteral("Precisión alta (Renderizado preciso de efectos)"),
              QStringLiteral("Precisione elevata (Rendering accurato degli effetti)"),
              QStringLiteral("Precisão elevada (Renderização precisa de efeitos)"),
              QStringLiteral("高精度模式（精确渲染特效与缓冲区）"),
              QStringLiteral("高精度モード（エフェクトとバッファを正確に描画）"),
              QStringLiteral("높은 정밀도 (이펙트 및 버퍼 정밀 렌더링)"),
              QStringLiteral("دقة عالية (عرض دقيق للمؤثرات والذاكرة)"))
        : StormLang11(
              QStringLiteral("Обычная точность (Low/Normal - максимальный FPS)"),
              QStringLiteral("Normal Accuracy (Maximum FPS performance)"),
              QStringLiteral("Normale Genauigkeit (Maximale FPS-Leistung)"),
              QStringLiteral("Précision normale (Performances FPS maximales)"),
              QStringLiteral("Precisión normal (Máximo rendimiento de FPS)"),
              QStringLiteral("Precisione normale (Massime prestazioni FPS)"),
              QStringLiteral("Precisão normal (Desempenho máximo de FPS)"),
              QStringLiteral("标准精度模式（最大化帧率性能）"),
              QStringLiteral("標準精度モード（最大FPSパフォーマンス）"),
              QStringLiteral("표준 정밀도 (최대 FPS 성능)"),
              QStringLiteral("دقة قياسية (أقصى أداء للإطارات)"));
    statusBar()->showMessage(gpu_title + QStringLiteral(" - ") + gpu_sub, 3500);
    if (in_game_notification) {
        in_game_notification->ShowNotification(gpu_title, gpu_sub, is_high ? QColor(245, 158, 11) : QColor(16, 185, 129), QStringLiteral("⚙️"), 2400);
    }
}

void MainWindow::OnHealGraphicsArtifacts() {
    ApplyStatusBarSwitchableSetting(Settings::values.gpu_accuracy, Settings::GpuAccuracy::High,
                                    m_session_backup, m_session_backup.gpu_accuracy,
                                    current_game_path);
    ApplyStatusBarSwitchableSetting(Settings::values.dma_accuracy, Settings::DmaAccuracy::Safe,
                                    m_session_backup, m_session_backup.dma_accuracy,
                                    current_game_path);
    ApplyStatusBarSwitchableSetting(Settings::values.gpu_fence_behavior,
                                    Settings::GpuFenceBehavior::Accurate,
                                    m_session_backup, m_session_backup.gpu_fence_behavior,
                                    current_game_path);
    Settings::values.use_reactive_flushing.SetValue(true);
    Settings::values.sync_memory_operations.SetValue(true);
    ApplyDynamicSettingChange();
    UpdateStatusButtons();
    const QString heal_title = StormLang11(
        QStringLiteral("АВТОЛЕЧЕНИЕ ГРАФИКИ"),
        QStringLiteral("GRAPHICS AUTO-HEAL"),
        QStringLiteral("GRAFIK-AUTO-HEILUNG"),
        QStringLiteral("AUTO-RÉPARATION GRAPHIQUE"),
        QStringLiteral("AUTORREPARACIÓN GRÁFICA"),
        QStringLiteral("AUTO-RIPARAZIONE GRAFICA"),
        QStringLiteral("AUTORREPARAÇÃO GRÁFICA"),
        QStringLiteral("图形自动修复"),
        QStringLiteral("グラフィックス自動修復"),
        QStringLiteral("그래픽 자동 복구"),
        QStringLiteral("الإصلاح التلقائي للرسوميات"));
    const QString heal_msg = StormLang11(
        QStringLiteral("Включены GPU High + Safe DMA + Accurate Barriers + Reactive Flushing"),
        QStringLiteral("Enabled GPU High + Safe DMA + Accurate Barriers + Reactive Flushing"),
        QStringLiteral("GPU High + Safe DMA + Accurate Barriers + Reactive Flushing aktiviert"),
        QStringLiteral("GPU High + Safe DMA + Accurate Barriers + Reactive Flushing activés"),
        QStringLiteral("Activado GPU High + Safe DMA + Accurate Barriers + Reactive Flushing"),
        QStringLiteral("Attivati GPU High + Safe DMA + Accurate Barriers + Reactive Flushing"),
        QStringLiteral("Ativado GPU High + Safe DMA + Accurate Barriers + Reactive Flushing"),
        QStringLiteral("已启用：GPU 高精度 + 安全 DMA + 精确屏障 + 响应式刷新"),
        QStringLiteral("GPU High + Safe DMA + 正確なバリア + 反応型フラッシュを適用"),
        QStringLiteral("GPU 높음 + 안전 DMA + 정밀 배리어 + 반응형 플러싱 활성화됨"),
        QStringLiteral("تم تفعيل الدقة العالية وحواجز المزامنة الدقيقة"));
    statusBar()->showMessage(heal_title + QStringLiteral(" - ") + heal_msg, 5000);
    if (in_game_notification) {
        in_game_notification->ShowNotification(heal_title, heal_msg, QColor(52, 211, 153), QStringLiteral("✨"), 3200);
    }
}

void MainWindow::OnMute() {
    const bool muted = !Settings::values.audio_muted.GetValue();
    Settings::values.audio_muted.SetValue(muted);
    ApplyDynamicSettingChange();
    UpdateVolumeUI();
    UpdateMuteButton();
    const QString aud_title = StormLang11(
        QStringLiteral("🔊 АУДИОСИСТЕМА"),
        QStringLiteral("🔊 AUDIO SYSTEM"),
        QStringLiteral("🔊 AUDIOSYSTEM"),
        QStringLiteral("🔊 SYSTÈME AUDIO"),
        QStringLiteral("🔊 SISTEMA DE AUDIO"),
        QStringLiteral("🔊 SISTEMA AUDIO"),
        QStringLiteral("🔊 SISTEMA DE ÁUDIO"),
        QStringLiteral("🔊 音频系统"),
        QStringLiteral("🔊 オーディオシステム"),
        QStringLiteral("🔊 오디오 시스템"),
        QStringLiteral("🔊 النظام الصوتي"));
    const QString aud_sub = muted
        ? StormLang11(
              QStringLiteral("Звук эмулятора отключён (Mute)"),
              QStringLiteral("Emulator audio muted"),
              QStringLiteral("Emulator-Ton stummgeschaltet"),
              QStringLiteral("Son de l'émulateur coupé"),
              QStringLiteral("Audio del emulador silenciado"),
              QStringLiteral("Audio dell'emulatore disattivato"),
              QStringLiteral("Áudio do emulador silenciado"),
              QStringLiteral("模拟器已静音"),
              QStringLiteral("エミュレーターの音声をミュートしました"),
              QStringLiteral("에뮬레이터 음소거됨"),
              QStringLiteral("تم كتم صوت المحاكي"))
        : StormLang11(
              QStringLiteral("Звук включён - Громкость: %1%"),
              QStringLiteral("Audio unmuted - Volume: %1%"),
              QStringLiteral("Ton eingeschaltet - Lautstärke: %1%"),
              QStringLiteral("Son activé - Volume : %1 %"),
              QStringLiteral("Audio activado - Volumen: %1%"),
              QStringLiteral("Audio attivato - Volume: %1%"),
              QStringLiteral("Áudio ativado - Volume: %1%"),
              QStringLiteral("已取消静音 - 当前音量：%1%"),
              QStringLiteral("ミュート解除 - 音量: %1%"),
              QStringLiteral("음소거 해제 - 볼륨: %1%"),
              QStringLiteral("تم إلغاء كتم الصوت - مستوى الصوت: %1%")).arg(Settings::values.volume.GetValue());
    if (in_game_notification) {
        in_game_notification->ShowNotification(aud_title, aud_sub, muted ? QColor(239, 68, 68) : QColor(0, 229, 255), muted ? QStringLiteral("🔇") : QStringLiteral("🔊"), 2000);
    }
}

void MainWindow::OnDecreaseVolume() {
    Settings::values.audio_muted.SetValue(false);
    const auto current_volume = static_cast<s32>(Settings::values.volume.GetValue());
    int step = 5;
    if (current_volume <= 30) {
        step = 2;
    }
    if (current_volume <= 6) {
        step = 1;
    }
    const int new_vol = (std::max)(current_volume - step, 0);
    Settings::values.volume.SetValue(new_vol);
    ApplyDynamicSettingChange();
    UpdateVolumeUI();
    UpdateMuteButton();
    if (in_game_notification) {
        const QString v_title = StormLang11(
            QStringLiteral("🔉 ГРОМКОСТЬ ЗВУКА"),
            QStringLiteral("🔉 AUDIO VOLUME"),
            QStringLiteral("🔉 LAUTSTÄRKE"),
            QStringLiteral("🔉 VOLUME AUDIO"),
            QStringLiteral("🔉 VOLUMEN DE AUDIO"),
            QStringLiteral("🔉 VOLUME AUDIO"),
            QStringLiteral("🔉 VOLUME DE ÁUDIO"),
            QStringLiteral("🔉 音量调节"),
            QStringLiteral("🔉 音量調整"),
            QStringLiteral("🔉 볼륨 조절"),
            QStringLiteral("🔉 مستوى الصوت"));
        const QString v_sub = StormLang11(
            QStringLiteral("Текущий уровень громкости: %1%"),
            QStringLiteral("Current volume level: %1%"),
            QStringLiteral("Aktuelle Lautstärke: %1%"),
            QStringLiteral("Niveau de volume actuel : %1 %"),
            QStringLiteral("Nivel de volumen actual: %1%"),
            QStringLiteral("Livello volume attuale: %1%"),
            QStringLiteral("Nível de volume atual: %1%"),
            QStringLiteral("当前音量水平：%1%"),
            QStringLiteral("現在の音量レベル: %1%"),
            QStringLiteral("현재 볼륨 수준: %1%"),
            QStringLiteral("مستوى الصوت الحالي: %1%")).arg(new_vol);
        in_game_notification->ShowNotification(v_title, v_sub, QColor(0, 229, 255), QStringLiteral("🔉"), 1800);
    }
}

void MainWindow::OnIncreaseVolume() {
    Settings::values.audio_muted.SetValue(false);
    const auto current_volume = static_cast<s32>(Settings::values.volume.GetValue());
    int step = 5;
    if (current_volume < 30) {
        step = 2;
    }
    if (current_volume < 6) {
        step = 1;
    }
    const int new_vol = (std::min)(current_volume + step, 200);
    Settings::values.volume.SetValue(new_vol);
    ApplyDynamicSettingChange();
    UpdateVolumeUI();
    UpdateMuteButton();
    if (in_game_notification) {
        const QString v_title = StormLang11(
            QStringLiteral("🔊 ГРОМКОСТЬ ЗВУКА"),
            QStringLiteral("🔊 AUDIO VOLUME"),
            QStringLiteral("🔊 LAUTSTÄRKE"),
            QStringLiteral("🔊 VOLUME AUDIO"),
            QStringLiteral("🔊 VOLUMEN DE AUDIO"),
            QStringLiteral("🔊 VOLUME AUDIO"),
            QStringLiteral("🔊 VOLUME DE ÁUDIO"),
            QStringLiteral("🔊 音量调节"),
            QStringLiteral("🔊 音量調整"),
            QStringLiteral("🔊 볼륨 조절"),
            QStringLiteral("🔊 مستوى الصوت"));
        const QString v_sub = StormLang11(
            QStringLiteral("Текущий уровень громкости: %1%"),
            QStringLiteral("Current volume level: %1%"),
            QStringLiteral("Aktuelle Lautstärke: %1%"),
            QStringLiteral("Niveau de volume actuel : %1 %"),
            QStringLiteral("Nivel de volumen actual: %1%"),
            QStringLiteral("Livello volume attuale: %1%"),
            QStringLiteral("Nível de volume atual: %1%"),
            QStringLiteral("当前音量水平：%1%"),
            QStringLiteral("現在の音量レベル: %1%"),
            QStringLiteral("현재 볼륨 수준: %1%"),
            QStringLiteral("مستوى الصوت الحالي: %1%")).arg(new_vol);
        in_game_notification->ShowNotification(v_title, v_sub, QColor(0, 229, 255), QStringLiteral("🔊"), 1800);
    }
}

void MainWindow::OnToggleAdaptingFilter() {
    auto filter = Settings::values.scaling_filter.GetValue();
    filter = Settings::ScalingFilter(u32(filter) + 1);
    if (u32(filter) > u32(Settings::EnumMetadata<Settings::ScalingFilter>::GetLast()))
        filter = Settings::EnumMetadata<Settings::ScalingFilter>::GetFirst();
    ApplyStatusBarSwitchableSetting(Settings::values.scaling_filter, filter,
                                    m_session_backup, m_session_backup.scaling_filter,
                                    current_game_path);
    filter_status_button->setChecked(true);
    ApplyDynamicSettingChange();
    UpdateFilterText();
    if (in_game_notification && filter_status_button) {
        const QString f_title = StormLang11(
            QStringLiteral("ФИЛЬТР МАСШТАБИРОВАНИЯ"),
            QStringLiteral("SCALING FILTER"),
            QStringLiteral("SKALIERUNGSFILTER"),
            QStringLiteral("FILTRE DE MISE À L'ÉCHELLE"),
            QStringLiteral("FILTRO DE ESCALADO"),
            QStringLiteral("FILTRO DI SCALATURA"),
            QStringLiteral("FILTRO DE ESCALA"),
            QStringLiteral("缩放过滤器"),
            QStringLiteral("スケーリングフィルター"),
            QStringLiteral("스케일링 필터"),
            QStringLiteral("مرشح تحجيم الصورة"));
        const QString f_sub = StormLang11(
            QStringLiteral("Активный фильтр изображения: %1"),
            QStringLiteral("Active scaling filter: %1"),
            QStringLiteral("Aktiver Skalierungsfilter: %1"),
            QStringLiteral("Filtre actif : %1"),
            QStringLiteral("Filtro de escalado activo: %1"),
            QStringLiteral("Filtro di scalatura attivo: %1"),
            QStringLiteral("Filtro de escala ativo: %1"),
            QStringLiteral("当前缩放过滤器：%1"),
            QStringLiteral("有効なスケーリングフィルター: %1"),
            QStringLiteral("활성 스케일링 필터: %1"),
            QStringLiteral("مرشح التحجيم النشط: %1")).arg([&]() {
            QString raw = filter_status_button->text();
            const int colon = raw.indexOf(QLatin1Char(':'));
            return (colon >= 0) ? raw.mid(colon + 1).trimmed() : raw.trimmed();
        }());
        in_game_notification->ShowNotification(f_title, f_sub, QColor(56, 189, 248), QString{}, 2400);
    }
}

void MainWindow::OnToggleGraphicsAPI() {
    auto api = Settings::values.renderer_backend.GetValue();
    switch (api) {
#ifdef HAS_OPENGL
    case Settings::RendererBackend::Vulkan:
        api = Settings::RendererBackend::OpenGL_GLSL;
        break;
    case Settings::RendererBackend::OpenGL_GLSL:
        api = Settings::RendererBackend::OpenGL_GLASM;
        break;
    case Settings::RendererBackend::OpenGL_GLASM:
        api = Settings::RendererBackend::OpenGL_SPIRV;
        break;
    case Settings::RendererBackend::OpenGL_SPIRV:
        api = Settings::RendererBackend::Null;
        break;
#else
    case Settings::RendererBackend::Vulkan:
        api = Settings::RendererBackend::Null;
        break;
#endif
    case Settings::RendererBackend::Null:
        api = Settings::RendererBackend::Vulkan;
        break;
    default:
        break;
    }
    ApplyStatusBarSwitchableSettingNoBackup(Settings::values.renderer_backend, api,
                                            current_game_path);
    renderer_status_button->setChecked(api == Settings::RendererBackend::Vulkan);
    ApplyDynamicSettingChange();
    UpdateAPIText();
}

void MainWindow::OnConfigurePerGame() {
    if (!emulation_running || !QtCommon::system || !QtCommon::system->IsPoweredOn()) {
        return;
    }
    const u64 title_id = QtCommon::system->GetApplicationProcessProgramID();
    OpenPerGameConfiguration(title_id, current_game_path.toStdString());
}

void MainWindow::OnModManagerDialog() {
    u64 title_id = 0;
    QString game_path;
    QString game_name;

    if (QtCommon::system->IsPoweredOn()) {
        title_id = QtCommon::system->GetApplicationProcessProgramID();
        game_path = current_game_path;
        game_name = m_current_addons_game_name;
    } else if (m_current_addons_title_id != 0) {
        title_id = m_current_addons_title_id;
        game_path = QString::fromStdString(m_current_addons_game_path);
        game_name = m_current_addons_game_name;
    }

    if (title_id == 0) {
        QMessageBox::information(this, tr("Менеджер модов"),
                                 tr("Выберите игру из списка или запустите эмуляцию для управления модами."));
        return;
    }

    ModManagerDialog dialog(this, *QtCommon::system, title_id, game_path, game_name);
    dialog.exec();
    if (UISettings::values.is_game_list_reload_pending.exchange(false)) {
        if (!game_list->RefreshTitle(title_id, true)) {
            game_list->SchedulePopulateAsync();
        }
    }
}

void MainWindow::OnNandManagerDialog() {
    if (emulation_running) {
        return;
    }
    NandManagerDialog dialog(this, *QtCommon::system);
    dialog.exec();
}

void MainWindow::EjectAmiibo() {
    if (input_subsystem) {
        auto* virtual_amiibo = input_subsystem->GetVirtualAmiibo();
        if (virtual_amiibo) {
            virtual_amiibo->CloseAmiibo();
        }
    }
}

bool MainWindow::IsAmiiboActive() const {
    if (input_subsystem) {
        auto* virtual_amiibo = input_subsystem->GetVirtualAmiibo();
        if (virtual_amiibo) {
            return virtual_amiibo->GetCurrentState() == InputCommon::VirtualAmiibo::State::TagNearby;
        }
    }
    return false;
}

void MainWindow::OnCheatsDialog() {
    u64 title_id = 0;
    QString game_path;

    if (QtCommon::system->IsPoweredOn()) {
        title_id = QtCommon::system->GetApplicationProcessProgramID();
        game_path = current_game_path;
    } else if (m_current_addons_title_id != 0) {
        title_id = m_current_addons_title_id;
        game_path = QString::fromStdString(m_current_addons_game_path);
    }

    if (title_id == 0) {
        QMessageBox::information(this, tr("Чит-коды"),
                                 tr("Выберите игру из списка или запустите эмуляцию для настройки чит-кодов."));
        return;
    }

    CheatsDialog dialog(this, *QtCommon::system, title_id, game_path);
    dialog.exec();
}

bool MainWindow::IsIdleBackgroundWorkAllowed() const {
    // A-05: optional background work must not compete with a running game, must not run while
    // the window is hidden in the tray or minimized, and must not drain the battery.
    if (emulation_running || !isVisible() || isMinimized()) {
        return false;
    }
#ifdef _WIN32
    SYSTEM_POWER_STATUS power_status{};
    if (GetSystemPowerStatus(&power_status) && power_status.ACLineStatus == 0) {
        return false;
    }
#endif
    return true;
}

void MainWindow::StartSilentCheatsSync() {

    // Non-blocking silent background cheats sync for games in library

    // A-05: at most one sync per 24 hours. Titles that have no entry in the cheats database are
    // remembered for 7 days instead of being requested again on every launch, and all requests
    // share one QNetworkAccessManager (one connection pool) instead of one manager per title.
    constexpr qint64 SYNC_INTERVAL_SECS = 24 * 60 * 60;
    constexpr qint64 MISSING_RETRY_SECS = 7 * 24 * 60 * 60;
    const qint64 now_secs = QDateTime::currentSecsSinceEpoch();
    {
        QSettings sync_settings;
        const qint64 last_run =
            sync_settings.value(QStringLiteral("StormCheatsSync/last_run"), 0).toLongLong();
        if (last_run > 0 && now_secs - last_run >= 0 && now_secs - last_run < SYNC_INTERVAL_SECS) {
            return;
        }
        sync_settings.setValue(QStringLiteral("StormCheatsSync/last_run"), now_secs);
    }
    const QString cheats_root = QString::fromStdString(Common::FS::PathToUTF8String(
        Common::FS::GetEdenPath(Common::FS::EdenPath::EdenDir) / "cheats"));
    QDir().mkpath(cheats_root);

    const auto& content_provider = QtCommon::system->GetContentProvider();
    const auto entries = content_provider.ListEntriesFilter(FileSys::TitleType::Application,
                                                           FileSys::ContentRecordType::Program);
    QNetworkAccessManager* nam = StormNetwork::SharedManager();
    const QString user_agent =
        QStringLiteral("STORM_SWITCH_Emulator/%1").arg(QString::fromUtf8(Common::g_build_version));
    QSettings missing_settings;

    for (const auto& entry : entries) {
        const u64 tid = entry.title_id;
        if (tid == 0) continue;

        const QString tid_hex = QString(QStringLiteral("%1")).arg(tid, 16, 16, QLatin1Char('0')).toUpper();
        const QString game_cheats_dir = QDir(cheats_root).filePath(tid_hex);

        bool has_cheats = false;
        QDir dir(game_cheats_dir);
        if (dir.exists()) {
            const auto files = dir.entryInfoList(QStringList() << QStringLiteral("*.txt"), QDir::Files);
            for (const auto& file : files) {
                if (file.size() > 0) {
                    has_cheats = true;
                    break;
                }
            }
        }

        if (!has_cheats) {
            const QString missing_key = QStringLiteral("StormCheatsSync/missing/%1").arg(tid_hex);
            const qint64 missing_since = missing_settings.value(missing_key, 0).toLongLong();
            if (missing_since > 0 && now_secs - missing_since >= 0 &&
                now_secs - missing_since < MISSING_RETRY_SECS) {
                continue;
            }

            const QString url_str = QString(QStringLiteral("https://cdn.jsdelivr.net/gh/HamletDuFromage/switch-cheats-db@master/cheats/%1.json"))
                                        .arg(tid_hex);
            QNetworkRequest request{QUrl(url_str)};
            request.setHeader(QNetworkRequest::UserAgentHeader, user_agent);
            request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);

            auto* reply = nam->get(request);

            connect(reply, &QNetworkReply::finished, this, [reply, missing_key, game_cheats_dir, tid_hex]() {

                reply->deleteLater();

                const int http_status =
                    reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
                if (http_status == 404) {
                    QSettings missing_store;
                    missing_store.setValue(missing_key, QDateTime::currentSecsSinceEpoch());
                    return;
                }

                if (reply->error() == QNetworkReply::NoError &&

                    http_status == 200) {

                    QSettings missing_store;
                    missing_store.remove(missing_key);
                    const QByteArray data = reply->readAll();
                    QJsonDocument doc = QJsonDocument::fromJson(data);
                    if (doc.isObject()) {
                        const QJsonObject root = doc.object();
                        QString combined_cheats;
                        for (auto it = root.begin(); it != root.end(); ++it) {
                            const QString bid_key = it.key();
                            const QJsonObject bid_cheats = it.value().toObject();
                            QString bid_file_content;
                            for (auto c_it = bid_cheats.begin(); c_it != bid_cheats.end(); ++c_it) {
                                const QString cheat_body = c_it.value().toString();
                                if (!cheat_body.trimmed().isEmpty()) {
                                    bid_file_content += cheat_body.trimmed() + QStringLiteral("\n\n");
                                    combined_cheats += cheat_body.trimmed() + QStringLiteral("\n\n");
                                }
                            }
                            if (!bid_file_content.isEmpty()) {
                                QDir().mkpath(game_cheats_dir);
                                QFile bid_file(QDir(game_cheats_dir).filePath(QString(QStringLiteral("%1.txt")).arg(bid_key.toUpper())));
                                if (bid_file.open(QIODevice::WriteOnly | QIODevice::Text)) {
                                    QTextStream stream(&bid_file);
                                    stream << bid_file_content;
                                    bid_file.close();
                                }
                            }
                        }
                        if (!combined_cheats.isEmpty()) {
                            QDir().mkpath(game_cheats_dir);
                            QFile all_file(QDir(game_cheats_dir).filePath(QStringLiteral("cheats.txt")));
                            if (all_file.open(QIODevice::WriteOnly | QIODevice::Text)) {
                                QTextStream stream(&all_file);
                                stream << combined_cheats;
                                all_file.close();
                            }
                        }
                    }
                }
            });
        }
    }
}

void MainWindow::OpenPerGameConfiguration(u64 title_id, const std::string& file_name) {
    const auto v_file = Core::GetGameFileFromPath(QtCommon::vfs, file_name);

    Settings::SetConfiguringGlobal(false);
    EnsureVkDeviceRecordsPopulated(vk_device_records, this->window()->windowHandle());
    ConfigurePerGame dialog(this, title_id, file_name, vk_device_records, *QtCommon::system);
    dialog.LoadFromFile(v_file);

    const auto result = dialog.exec();

    if (result != QDialog::Accepted && !UISettings::values.configuration_applied) {
        Settings::RestoreGlobalState(QtCommon::system->IsPoweredOn());
        return;
    } else if (result == QDialog::Accepted) {
        dialog.ApplyConfiguration();
    }

    const auto reload = UISettings::values.is_game_list_reload_pending.exchange(false);
    if (reload) {
        if (!game_list->RefreshTitle(title_id, true)) {
            game_list->SchedulePopulateAsync();
        }
    } else {
        game_list->RefreshTitle(title_id, false);
    }

    // Do not cause the global config to write local settings into the config file
    const bool is_powered_on = QtCommon::system->IsPoweredOn();
    Settings::RestoreGlobalState(is_powered_on);
    QtCommon::system->HIDCore().ReloadInputDevices();
    if (is_powered_on) {
        Settings::UpdateGPUAccuracy();
        Settings::UpdateRescalingInfo();
        QtCommon::system->ApplySettings();
        if (render_window) {
            if (!Settings::IsAnyMouseModeActive()) {
                SetMouseCaptureState(false, false);
                render_window->SetHoverEnabled(false);
            } else {
                render_window->SetHoverEnabled(true);
            }
        }
    }

    UISettings::values.configuration_applied = false;

    if (!is_powered_on) {
        config->SaveAllValues();
    }
    UpdateStatusButtons();
}

void MainWindow::OnLoadAmiibo() {
    if (QtCommon::emu_thread == nullptr || !QtCommon::emu_thread->IsRunning() ||
        is_amiibo_file_select_active)
        return;

    auto* virtual_amiibo = input_subsystem->GetVirtualAmiibo();

    // If an amiibo is currently attached, ask if user wants to disconnect/remove it or load another
    if (virtual_amiibo->GetCurrentState() == InputCommon::VirtualAmiibo::State::TagNearby) {
        const auto reply = QMessageBox::question(
            this, tr("Amiibo"),
            tr("An Amiibo is currently active.\nDo you want to disconnect/remove it?"),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);
        if (reply == QMessageBox::Yes) {
            virtual_amiibo->CloseAmiibo();
            QMessageBox::information(this, tr("Amiibo"), tr("The current amiibo has been disconnected and removed."));
            return;
        }
    }

    if (virtual_amiibo->GetCurrentState() != InputCommon::VirtualAmiibo::State::WaitingForAmiibo) {
        QMessageBox::warning(this, tr("Error"), tr("The current game is not looking for amiibos"));
        return;
    }

    is_amiibo_file_select_active = true;
    const QString extensions{QStringLiteral("*.bin")};
    const QString file_filter = tr("Amiibo File (%1);; All Files (*.*)").arg(extensions);
    const QString filename = QFileDialog::getOpenFileName(this, tr("Load Amiibo"), {}, file_filter);
    is_amiibo_file_select_active = false;

    if (filename.isEmpty()) {
        return;
    }

    LoadAmiibo(filename);
}

void MainWindow::OnAmiiboOnlineDatabase() {
    QString current_game_hint = m_current_addons_game_name;
    if (current_game_hint.isEmpty()) {
        if (!current_game_path.isEmpty()) {
            current_game_hint = QFileInfo(current_game_path).completeBaseName();
        } else if (!last_filename_booted.isEmpty()) {
            current_game_hint = QFileInfo(last_filename_booted).completeBaseName();
        }
    }

    AmiiboBrowserDialog dialog(this, *QtCommon::system, current_game_hint);
    connect(&dialog, &AmiiboBrowserDialog::AmiiboSelectedForLoading, this, [this](const QString& path) {
        if (QtCommon::emu_thread && QtCommon::emu_thread->IsRunning()) {
            LoadAmiibo(path);
        }
    });
    connect(&dialog, &AmiiboBrowserDialog::AmiiboRemoveRequested, this, [this]() {
        auto* virtual_amiibo = input_subsystem->GetVirtualAmiibo();
        if (virtual_amiibo) {
            virtual_amiibo->CloseAmiibo();
        }
    });
    dialog.exec();
}

void MainWindow::OnTranslateScreen() {
    if (!m_game_translator) {
        m_game_translator = new GameTranslator(*QtCommon::system, this);
    }
    if (m_game_translator->IsOverlayVisible()) {
        m_game_translator->DismissOverlay();
        return;
    }

    if (render_window && QtCommon::system && QtCommon::system->IsPoweredOn()) {
        QImage lastFrame = render_window->GetLastFrame();
        if (!lastFrame.isNull()) {
            m_game_translator->TranslateFrame(lastFrame);
            return;
        }
        QPointer<GameTranslator> safeTranslator = m_game_translator;
        render_window->CaptureFrame([safeTranslator](const QImage& frame) {
            if (safeTranslator && !frame.isNull()) {
                safeTranslator->TranslateFrame(frame);
            }
        });
    } else {
        m_game_translator->show();
        m_game_translator->raise();
        m_game_translator->activateWindow();
    }
}

void MainWindow::OnOpenTranslatorSettings() {
    if (!m_game_translator) {
        m_game_translator = new GameTranslator(*QtCommon::system, this);
    }
    m_game_translator->show();
    m_game_translator->raise();
    m_game_translator->activateWindow();
    if (floating_translate_button) {
        connect(m_game_translator, &QDialog::finished, this, [this](int) {
            if (floating_translate_button) {
                const bool enable_floating = UISettings::values.enable_floating_translate_button.GetValue();
                floating_translate_button->SetVisibleState(enable_floating && emulation_running);
            }
        }, Qt::UniqueConnection);
    }
    m_game_translator->show();
}

// TODO(crueter): does this need to be ported to QML?
bool MainWindow::question(QWidget* parent, const QString& title, const QString& text,
                          QMessageBox::StandardButtons buttons,
                          QMessageBox::StandardButton defaultButton) {
    QMessageBox* box_dialog = new QMessageBox(parent);
    box_dialog->setWindowTitle(title);
    box_dialog->setText(text);
    box_dialog->setStandardButtons(buttons);
    box_dialog->setDefaultButton(defaultButton);

    ControllerNavigation* controller_navigation =
        new ControllerNavigation(QtCommon::system->HIDCore(), box_dialog);
    connect(controller_navigation, &ControllerNavigation::TriggerKeyboardEvent,
            [box_dialog](Qt::Key key) {
                QKeyEvent* event = new QKeyEvent(QEvent::KeyPress, key, Qt::NoModifier);
                QCoreApplication::postEvent(box_dialog, event);
            });
    int res = box_dialog->exec();

    controller_navigation->UnloadController();
    return res == QMessageBox::Yes;
}

void MainWindow::LoadAmiibo(const QString& filename) {
    auto* virtual_amiibo = input_subsystem->GetVirtualAmiibo();
    const QString title = tr("Error loading Amiibo data");

    // Automatically close existing amiibo before injecting new one
    if (virtual_amiibo->GetCurrentState() == InputCommon::VirtualAmiibo::State::TagNearby) {
        virtual_amiibo->CloseAmiibo();
    }

    switch (virtual_amiibo->LoadAmiibo(filename.toStdString())) {
    case InputCommon::VirtualAmiibo::Info::NotAnAmiibo:
        QMessageBox::warning(this, title, tr("The selected file is not a valid amiibo"));
        break;
    case InputCommon::VirtualAmiibo::Info::UnableToLoad:
        QMessageBox::warning(this, title, tr("The selected file is already on use"));
        break;
    case InputCommon::VirtualAmiibo::Info::WrongDeviceState:
        QMessageBox::warning(this, title, tr("The current game is not looking for amiibos"));
        break;
    case InputCommon::VirtualAmiibo::Info::Unknown:
        QMessageBox::warning(this, title, tr("An unknown error occurred"));
        break;
    default:
        break;
    }
}

void MainWindow::OnOpenRootDataFolder() {
    QtCommon::Game::OpenRootDataFolder();
}

void MainWindow::OnOpenNANDFolder() {
    QtCommon::Game::OpenNANDFolder();
}

void MainWindow::OnOpenSDMCFolder() {
    QtCommon::Game::OpenSDMCFolder();
}

void MainWindow::OnOpenModFolder() {
    QtCommon::Game::OpenModFolder();
}

void MainWindow::OnOpenLogFolder() {
    QtCommon::Game::OpenLogFolder();
}

void MainWindow::OnVerifyInstalledContents() {
    if (emulation_running) {
        return;
    }
    QtCommon::Content::VerifyInstalledContents();

}


void MainWindow::OnInstallFirmware() {
    if (emulation_running || (QtCommon::emu_thread != nullptr && QtCommon::emu_thread->IsRunning())) {
        return;
    }
    QtCommon::Content::InstallFirmware();

    OnCheckFirmwareDecryption();

}


void MainWindow::OnInstallFirmwareFromZIP() {
    if (emulation_running || (QtCommon::emu_thread != nullptr && QtCommon::emu_thread->IsRunning())) {
        return;
    }
    QtCommon::Content::InstallFirmwareZip();
    OnCheckFirmwareDecryption();
}

void MainWindow::OnInstallFirmwareOnline() {
    if (QtCommon::emu_thread != nullptr && QtCommon::emu_thread->IsRunning())
        return;

    OnlineToolsDialog dialog(this, *QtCommon::system, OnlineToolType::Firmware);
    if (dialog.exec() == QDialog::Accepted) {
        OnCheckFirmwareDecryption();
        game_list->SchedulePopulateAsync();
    }
}

// TODO(crueter): QtCommon this: game list populate can be a signal?
void MainWindow::OnInstallDecryptionKeys() {
    // Don't do this while emulation is running.
    if (QtCommon::emu_thread != nullptr && QtCommon::emu_thread->IsRunning())
        return;

    QtCommon::Content::InstallKeys();

    game_list->SchedulePopulateAsync();
    OnCheckFirmwareDecryption();
}

void MainWindow::OnInstallKeysFromZIP() {
    if (QtCommon::emu_thread != nullptr && QtCommon::emu_thread->IsRunning())
        return;

    QtCommon::Content::InstallKeysZip();
    game_list->SchedulePopulateAsync();
    OnCheckFirmwareDecryption();
}

void MainWindow::OnInstallKeysOnline() {
    if (QtCommon::emu_thread != nullptr && QtCommon::emu_thread->IsRunning())
        return;

    OnlineToolsDialog dialog(this, *QtCommon::system, OnlineToolType::Keys);
    if (dialog.exec() == QDialog::Accepted) {
        OnCheckFirmwareDecryption();
        game_list->SchedulePopulateAsync();
    }
}

