// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "storm_switch/main_window_internal.h"
#include "storm_switch/common/storm_icons.h"

std::string MainWindow::CreateTASFramesString(
    std::array<size_t, InputCommon::TasInput::PLAYER_NUMBER> frames) const {
    std::string string = "";
    size_t maxPlayerIndex = 0;
    for (size_t i = 0; i < frames.size(); i++) {
        if (frames[i] != 0) {
            if (maxPlayerIndex != 0)
                string += ", ";
            while (maxPlayerIndex++ != i)
                string += "0, ";
            string += std::to_string(frames[i]);
        }
    }
    return string;
}

QString MainWindow::GetTasStateDescription() const {
    auto [tas_status, current_tas_frame, total_tas_frames] = input_subsystem->GetTas()->GetStatus();
    std::string tas_frames_string = CreateTASFramesString(total_tas_frames);
    switch (tas_status) {
    case InputCommon::TasInput::TasState::Running:
        return tr("TAS state: Running %1/%2")
            .arg(current_tas_frame)
            .arg(QString::fromStdString(tas_frames_string));
    case InputCommon::TasInput::TasState::Recording:
        return tr("TAS state: Recording %1").arg(total_tas_frames[0]);
    case InputCommon::TasInput::TasState::Stopped:
        return tr("TAS state: Idle %1/%2")
            .arg(current_tas_frame)
            .arg(QString::fromStdString(tas_frames_string));
    default:
        return tr("TAS State: Invalid");
    }
}

void MainWindow::OnTasStateChanged() {
    bool is_running = false;
    bool is_recording = false;
    if (emulation_running) {
        const InputCommon::TasInput::TasState tas_status =
            std::get<0>(input_subsystem->GetTas()->GetStatus());
        is_running = tas_status == InputCommon::TasInput::TasState::Running;
        is_recording = tas_status == InputCommon::TasInput::TasState::Recording;
    }

    ui->action_TAS_Start->setText(is_running ? tr("&Stop Running") : tr("&Start"));
    ui->action_TAS_Record->setText(is_recording ? tr("Stop R&ecording") : tr("R&ecord"));

    ui->action_TAS_Start->setEnabled(emulation_running);
    ui->action_TAS_Record->setEnabled(emulation_running);
    ui->action_TAS_Reset->setEnabled(emulation_running);
}

void MainWindow::ScheduleStatusBarResponsiveUpdate() {
    if (m_statusbar_responsive_dirty || m_is_closing_window) {
        return;
    }
    m_statusbar_responsive_dirty = true;
    QPointer<MainWindow> safe_this(this);
    QTimer::singleShot(0, this, [safe_this]() {
        if (!safe_this || safe_this->m_is_closing_window ||
            !safe_this->m_statusbar_responsive_dirty) {
            return;
        }
        safe_this->m_statusbar_responsive_dirty = false;
        safe_this->UpdateStatusBarResponsiveVisibility();
    });
}

void MainWindow::UpdateStatusBarResponsiveVisibility() {
    if (m_updating_statusbar_visibility || m_is_closing_window) {
        return;
    }
    QStatusBar* sb = statusBar();
    if (!sb || sb->isHidden() || m_status_groups.size() < 8) {
        return;
    }
    const int raw_win_w = width();
    const int raw_sb_w = sb->width();
    const int sb_width = (raw_win_w > 0) ? raw_win_w : raw_sb_w;
    if (sb_width <= 0) {
        return;
    }

    struct ReentrancyGuard {
        bool& flag;
        ~ReentrancyGuard() {
            flag = false;
        }
    };
    m_updating_statusbar_visibility = true;
    ReentrancyGuard guard{m_updating_statusbar_visibility};
    m_statusbar_responsive_dirty = false;

    const QMargins sb_margins = sb->contentsMargins();
    const int sb_spacing =
        (sb->layout() && sb->layout()->spacing() >= 0) ? sb->layout()->spacing() : 6;
    const int safety_margin = sb->isSizeGripEnabled() ? 28 : 12;
    const int available_width =
        std::max(0, sb_width - sb_margins.left() - sb_margins.right() - safety_margin);

    auto is_button_user_eligible = [this](const QWidget* w) -> bool {
        if (!w || w->property("stormUserHidden").toBool()) {
            return false;
        }
        if (w == refresh_button && emulation_running) {
            return false;
        }
        if (w == firmware_label) {
            const auto* fw_btn = qobject_cast<const QPushButton*>(w);
            if (fw_btn && fw_btn->text().isEmpty()) {
                return false;
            }
        }
        return true;
    };

    auto compute_group_width = [&is_button_user_eligible](QWidget* group) -> int {
        if (!group || group->property("stormUserHidden").toBool()) {
            return 0;
        }
        auto* btn_row =
            group->findChild<QWidget*>(QStringLiteral("StatusBarBtnRow"), Qt::FindDirectChildrenOnly);
        if (!btn_row) {
            return !group->isHidden() ? std::max(group->sizeHint().width(), group->minimumWidth())
                                      : 0;
        }
        int btn_count = 0;
        int btns_w = 0;
        const int btn_spacing = (btn_row->layout() && btn_row->layout()->spacing() >= 0)
                                    ? btn_row->layout()->spacing()
                                    : 2;
        for (auto* child :
             btn_row->findChildren<QWidget*>(QString{}, Qt::FindDirectChildrenOnly)) {
            if (!is_button_user_eligible(child)) {
                continue;
            }
            const int cw = std::max(child->sizeHint().width(), child->minimumWidth());
            btns_w += cw;
            if (btn_count > 0) {
                btns_w += btn_spacing;
            }
            ++btn_count;
        }
        if (btn_count == 0) {
            return 0;
        }
        auto* header_btn = group->findChild<QWidget*>(QStringLiteral("StatusBarGroupLabel"),
                                                      Qt::FindDirectChildrenOnly);
        const int header_w =
            header_btn ? std::max(header_btn->sizeHint().width(), header_btn->minimumWidth()) : 24;
        const int grp_spacing =
            (group->layout() && group->layout()->spacing() >= 0) ? group->layout()->spacing() : 2;
        const QMargins grp_margins =
            group->layout() ? group->layout()->contentsMargins() : QMargins(3, 2, 3, 2);
        // +14px accounts for QSS StatusBarGroup margin (0 2px), border (1px*2), and padding (1px 4px)
        const int computed_w =
            header_w + grp_spacing + btns_w + grp_margins.left() + grp_margins.right() + 14;
        if (!group->isHidden()) {
            return std::max(group->sizeHint().width(), computed_w);
        }
        return computed_w;
    };

    auto set_visible_if_needed = [](QWidget* w, bool visible) {
        if (w && w->isHidden() == visible) {
            w->setVisible(visible);
        }
    };

    int fixed_width = 0;

    // Always-visible non-collapsible groups: Group 0 (Controls) and Group 5 (Mode)
    // Still hide the capsule if user hid it or 0 child buttons are eligible (prevents orphan icons).
    for (size_t idx : {size_t{0}, size_t{5}}) {
        QWidget* grp = m_status_groups[idx];
        const int gw = compute_group_width(grp);
        set_visible_if_needed(grp, gw > 0);
        if (gw > 0) {
            fixed_width += gw + sb_spacing;
        }
    }

    if (footer_customize_button && !footer_customize_button->isHidden()) {
        fixed_width += std::max(footer_customize_button->sizeHint().width(),
                                footer_customize_button->minimumWidth()) +
                       sb_spacing;
    }
    if (tas_label && !tas_label->isHidden()) {
        fixed_width += std::max(tas_label->sizeHint().width(), tas_label->minimumWidth()) + sb_spacing;
    }
    if (message_label && !message_label->isHidden()) {
        fixed_width += std::max(message_label->minimumSizeHint().width(), 8) + sb_spacing;
    }
    for (QLabel* lbl : {shader_building_label, res_scale_label, emu_speed_label, game_fps_label,
                        emu_frametime_label, emu_ram_label}) {
        if (lbl && !lbl->isHidden()) {
            fixed_width += std::max(lbl->sizeHint().width(), lbl->minimumWidth()) + sb_spacing;
        }
    }

    // Collapsible tiers in exact hiding order (1 -> 2 -> 3 -> 4 -> 5 -> 6):
    // 1. ASTC (group 4: astc_decode_button, astc_recompress_button)
    // 2. Add-ons & Auto-Fix (group 1: addons_status_button, gamefix_status_button)
    // 3. Render API & GPU (group 2: renderer_status_button, gpu_accuracy_button, ...)
    // 4. Filter & Resolution (group 3: filter_status_button, res_scale_button, ...)
    // 5. Network (group 7: multiplayer_state->GetStatusButton())
    // 6. Firmware (group 6: firmware_label)
    static constexpr std::array<size_t, 6> kHideOrderGroupIndices = {4, 1, 2, 3, 7, 6};

    std::array<int, 6> tier_widths{};
    int total_width = fixed_width;
    for (size_t t = 0; t < kHideOrderGroupIndices.size(); ++t) {
        const int gw = compute_group_width(m_status_groups[kHideOrderGroupIndices[t]]);
        tier_widths[t] = gw;
        if (gw > 0) {
            total_width += gw + sb_spacing;
        }
    }

    for (size_t t = 0; t < kHideOrderGroupIndices.size(); ++t) {
        QWidget* grp = m_status_groups[kHideOrderGroupIndices[t]];
        const int gw = tier_widths[t];
        if (gw <= 0) {
            set_visible_if_needed(grp, false);
            continue;
        }
        if (total_width > available_width) {
            set_visible_if_needed(grp, false);
            total_width -= (gw + sb_spacing);
        } else {
            set_visible_if_needed(grp, true);
        }
    }
}

void MainWindow::UpdateStatusBar() {
    if (QtCommon::emu_thread == nullptr || !QtCommon::system || !QtCommon::system->IsPoweredOn() ||
        QtCommon::system->IsShuttingDown() || m_is_stopping_emulation || !emulation_running) {
        status_bar_update_timer.stop();
        return;
    }

    if (Settings::values.tas_enable) {
        tas_label->setText(GetTasStateDescription());
        tas_label->setVisible(true);
    } else {
        tas_label->clear();
        tas_label->setVisible(false);
    }

    auto results = QtCommon::system->GetAndResetPerfStats();
    auto& shader_notify = QtCommon::system->GPU().ShaderNotify();
    const int shaders_building = shader_notify.ShadersBuilding();

    emit statsUpdated(results, shader_notify);

    if (shaders_building > 0) {
        shader_building_label->setText(StormLang(
            QStringLiteral("Компиляция: %1 шейдер(ов)").arg(shaders_building),
            QStringLiteral("Compiling: %1 shader(s)").arg(shaders_building),
            QStringLiteral("Kompilierung: %1 Shader").arg(shaders_building),
            QStringLiteral("Compilation : %1 shader(s)").arg(shaders_building),
            QStringLiteral("编译中：%1 个着色器").arg(shaders_building),
            QStringLiteral("コンパイル中: %1 シェーダー").arg(shaders_building)
        ));
        if (!shader_building_label->property("compiling").toBool()) {
            shader_building_label->setProperty("compiling", true);
            shader_building_label->style()->unpolish(shader_building_label);
            shader_building_label->style()->polish(shader_building_label);
        }
        shader_building_label->setVisible(true);
    } else {
        shader_building_label->setVisible(false);
    }

    res_scale_label->setVisible(false);

    {
        static s32 last_active_present_mode = -2;
        static Settings::VSyncMode last_requested_vsync = Settings::VSyncMode::Fifo;
        const s32 cur_active =
            Settings::values.active_present_mode.load(std::memory_order_relaxed);
        const auto cur_requested = Settings::values.vsync_mode.GetValue();
        if (cur_active != last_active_present_mode || cur_requested != last_requested_vsync) {
            last_active_present_mode = cur_active;
            last_requested_vsync = cur_requested;
            UpdateVSyncText();
        }
    }

    const auto set_text_if_changed = [](QLabel* lbl, const QString& txt) {
        if (lbl && lbl->text() != txt) {
            lbl->setText(txt);
        }
    };

    const QString spd_str = QString::number(results.emulation_speed * 100.0, 'f', 0);
    if (Settings::values.use_speed_limit.GetValue()) {
        const QString limit_str = QString::number(Settings::SpeedLimit());
        set_text_if_changed(emu_speed_label, StormLang(
            QStringLiteral("Скорость: %1% / %2%").arg(spd_str, limit_str),
            QStringLiteral("Speed: %1% / %2%").arg(spd_str, limit_str),
            QStringLiteral("Geschwindigkeit: %1% / %2%").arg(spd_str, limit_str),
            QStringLiteral("Vitesse : %1% / %2%").arg(spd_str, limit_str),
            QStringLiteral("速度：%1% / %2%").arg(spd_str, limit_str),
            QStringLiteral("速度: %1% / %2%").arg(spd_str, limit_str)
        ));
    } else {
        set_text_if_changed(emu_speed_label, StormLang(
            QStringLiteral("Скорость: %1%").arg(spd_str),
            QStringLiteral("Speed: %1%").arg(spd_str),
            QStringLiteral("Geschwindigkeit: %1%").arg(spd_str),
            QStringLiteral("Vitesse : %1%").arg(spd_str),
            QStringLiteral("速度：%1%").arg(spd_str),
            QStringLiteral("速度: %1%").arg(spd_str)
        ));
    }
    // A-10: telemetry labels (#EmuSpeedLabel, #GameFpsLabel, #EmuFrametimeLabel, #EmuRamLabel)
    // are styled once in the global application stylesheet; no per-tick font/QSS work here.

    double display_fps = results.average_game_fps;
    if (std::isnan(display_fps) || display_fps <= 0.0) {
        display_fps = results.system_fps;
    } else if (results.system_fps > 0.0 && results.system_fps > display_fps && (results.system_fps - display_fps) > 5.0) {
        display_fps = results.system_fps;
    }
    if (std::isnan(display_fps) || display_fps < 0.0) {
        display_fps = 0.0;
    }

    QString fpsText;
    if (Settings::values.frame_gen.GetValue() && results.average_game_fps > 0.0) {
        const u32 mult = std::clamp<u32>(Settings::values.frame_gen_multiplier.GetValue(), 2, 4);
        const double base_fps = results.average_game_fps;
        const double gen_fps = base_fps * mult;
        fpsText = QStringLiteral("%1 FPS [LSFG %2X -> %3 FPS]").arg(std::round(base_fps), 0, 'f', 0).arg(mult).arg(std::round(gen_fps), 0, 'f', 0);
    } else {
        fpsText = QStringLiteral("%1 FPS").arg(std::round(display_fps), 0, 'f', 0);
    }
    if (!m_fpsSuffix.isEmpty())
        fpsText = fpsText % QStringLiteral(" (%1)").arg(m_fpsSuffix);

    set_text_if_changed(game_fps_label, fpsText);

    const double ft_ms = (std::isfinite(results.frametime) && results.frametime >= 0.0)
                             ? (results.frametime * 1000.0)
                             : 0.0;
    const QString ms_str = QString::number(ft_ms, 'f', 2);
    set_text_if_changed(emu_frametime_label, StormLangStorm11(
        QStringLiteral("%1 мс"), QStringLiteral("%1 ms"), QStringLiteral("%1 ms"), QStringLiteral("%1 ms"),
        QStringLiteral("%1 毫秒"), QStringLiteral("%1 ms"), QStringLiteral("%1 ms"), QStringLiteral("%1 ms"),
        QStringLiteral("%1 ms"), QStringLiteral("%1 ms"), QStringLiteral("%1 ms")).arg(ms_str));


    static double proc_ram_gb = 0.0;
    static double sys_used_gb = 0.0;
    static double sys_total_gb = 0.0;
    static u32 s_ram_sample_counter = 0;
    const bool sample_ram_now = (s_ram_sample_counter++ % 4U) == 0U;
#ifdef _WIN32
    if (sample_ram_now) {
        PROCESS_MEMORY_COUNTERS pmc{};
        pmc.cb = sizeof(pmc);
        if (K32GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc))) {
            proc_ram_gb = static_cast<double>(pmc.WorkingSetSize) / (1024.0 * 1024.0 * 1024.0);
        }
        MEMORYSTATUSEX mst{};
        mst.dwLength = sizeof(mst);
        if (GlobalMemoryStatusEx(&mst)) {
            sys_total_gb = static_cast<double>(mst.ullTotalPhys) / (1024.0 * 1024.0 * 1024.0);
            sys_used_gb = static_cast<double>(mst.ullTotalPhys - mst.ullAvailPhys) / (1024.0 * 1024.0 * 1024.0);
        }
    }
#endif
    if (emu_ram_label) {
        if (sample_ram_now) {
            const QString p_gb = QString::number(proc_ram_gb, 'f', 2);
            const QString u_gb = QString::number(sys_used_gb, 'f', 1);
            const QString t_gb = QString::number(sys_total_gb, 'f', 1);
            set_text_if_changed(emu_ram_label, StormLangStorm11(
                QStringLiteral("ОЗУ: %1 ГБ (%2/%3)").arg(p_gb, u_gb, t_gb),
                QStringLiteral("RAM: %1 GB (%2/%3)").arg(p_gb, u_gb, t_gb),
                QStringLiteral("RAM: %1 GB (%2/%3)").arg(p_gb, u_gb, t_gb),
                QStringLiteral("RAM : %1 Go (%2/%3)").arg(p_gb, u_gb, t_gb),
                QStringLiteral("内存: %1 GB (%2/%3)").arg(p_gb, u_gb, t_gb),
                QStringLiteral("RAM: %1 GB (%2/%3)").arg(p_gb, u_gb, t_gb),
                QStringLiteral("RAM: %1 GB (%2/%3)").arg(p_gb, u_gb, t_gb),
                QStringLiteral("RAM: %1 GB (%2/%3)").arg(p_gb, u_gb, t_gb),
                QStringLiteral("RAM: %1 GB (%2/%3)").arg(p_gb, u_gb, t_gb),
                QStringLiteral("RAM: %1 GB (%2/%3)").arg(p_gb, u_gb, t_gb),
                QStringLiteral("RAM: %1 GB (%2/%3)").arg(p_gb, u_gb, t_gb)));
        }
        emu_ram_label->setVisible(true);
    }
    emu_speed_label->setVisible(true);
    game_fps_label->setVisible(true);
    emu_frametime_label->setVisible(true);
    UpdateStatusBarResponsiveVisibility();
    static u32 s_fps_log_counter = 0;
    if (++s_fps_log_counter >= 40) {
        s_fps_log_counter = 0;
        LOG_INFO(Frontend, "Performance: FPS: {:.1f} | Frametime: {:.2f} ms | Speed: {:.0f}% | RAM: {:.2f} GB ({:.1f}/{:.1f} GB)",
                 display_fps, ft_ms, results.emulation_speed * 100.0, proc_ram_gb, sys_used_gb, sys_total_gb);
        Common::Log::WriteGameDiag(
            "PERF",
            fmt::format("fps={:.1f} frametime_ms={:.2f} speed_pct={:.0f} ram_gb={:.2f} sys_gb={:.1f}/{:.1f}",
                        display_fps, ft_ms, results.emulation_speed * 100.0, proc_ram_gb,
                        sys_used_gb, sys_total_gb));
    }

    if (qEnvironmentVariableIsSet("STORM_AUTOTEST_SAVESTATE")) {
        const bool is_cold_load_test = (qEnvironmentVariable("STORM_AUTOTEST_SAVESTATE") == QStringLiteral("2"));
        static u32 s_autotest_ticks = 0;
        static u32 s_zero_fps_ticks = 0;
        if (display_fps >= 45.0) {
            s_zero_fps_ticks = 0;
            ++s_autotest_ticks;
            if (is_cold_load_test) {
                if (s_autotest_ticks == 4) {
                    LOG_INFO(Frontend, "AutoTest: [Cold Load] Loading Slot 1 at {:.1f} FPS...", display_fps);
                    OnLoadStateSlot(1);
                } else if (s_autotest_ticks == 10) {
                    LOG_INFO(Frontend, "AutoTest: ALL SAVESTATE TESTS PASSED! Stable {:.1f} FPS after Cold Quick Load.", display_fps);
                    Core::FlushPendingSaveStates();
                    std::_Exit(0);
                }
            } else {
                if (s_autotest_ticks == 3) {
                    LOG_INFO(Frontend, "AutoTest: [Step 1/3] Saving State A (SHARED MEMORY) to Slot 2 at {:.1f} FPS...", display_fps);
                    OnSaveStateSlot(2);
                } else if (s_autotest_ticks == 22) {
                    LOG_INFO(Frontend, "AutoTest: [Step 2/3] In Initial Menu - Loading State A from Slot 2 at {:.1f} FPS...", display_fps);
                    OnLoadStateSlot(2);
                } else if (s_autotest_ticks == 28) {
                    LOG_INFO(Frontend, "AutoTest: ALL SAVESTATE TESTS PASSED! Stable {:.1f} FPS after multiple Quick Loads.", display_fps);
                    Core::FlushPendingSaveStates();
                    std::_Exit(0);
                }
            }
        } else if (s_autotest_ticks >= (is_cold_load_test ? 4u : 8u) && display_fps < 5.0) {
            if (++s_zero_fps_ticks >= 6) {
                LOG_ERROR(Frontend, "AutoTest: FAILED! FPS dropped to {:.1f} after Quick Save/Load!", display_fps);
                std::_Exit(2);
            }
        }
    }
    if (qEnvironmentVariableIsSet("STORM_AUTO_SCREENSHOT_PATH")) {
        const QString sc_path = qEnvironmentVariable("STORM_AUTO_SCREENSHOT_PATH");
        const u32 target_ticks = qEnvironmentVariableIsSet("STORM_AUTO_SCREENSHOT_TICKS")
                                     ? qEnvironmentVariable("STORM_AUTO_SCREENSHOT_TICKS").toUInt()
                                     : 28u;
        static u32 s_sc_ticks = 0;
        static u32 s_post_sc_ticks = 0;
        static bool s_sc_captured = false;
        static bool s_slot_loaded = false;
        if (display_fps >= 1.0) {
            ++s_sc_ticks;
            LOG_INFO(Frontend, "AutoScreenshot: tick={}/{} display_fps={:.1f}", s_sc_ticks, target_ticks, display_fps);
            if (qEnvironmentVariableIsSet("STORM_AUTO_LOAD_SLOT") && !s_slot_loaded && s_sc_ticks >= 4) {
                s_slot_loaded = true;
                OnLoadStateSlot(qEnvironmentVariable("STORM_AUTO_LOAD_SLOT").toInt());
            }
            if (qEnvironmentVariableIsSet("STORM_AUTO_PRESS_A") && render_window) {
                if (s_sc_ticks % 4 == 0) {
                    QKeyEvent p1(QEvent::KeyPress, Qt::Key_X, Qt::NoModifier);
                    QKeyEvent p2(QEvent::KeyPress, Qt::Key_M, Qt::NoModifier);
                    QKeyEvent p3(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
                    QCoreApplication::sendEvent(render_window, &p1);
                    QCoreApplication::sendEvent(render_window, &p2);
                    QCoreApplication::sendEvent(render_window, &p3);
                } else if (s_sc_ticks % 4 == 1) {
                    QKeyEvent r1(QEvent::KeyRelease, Qt::Key_X, Qt::NoModifier);
                    QKeyEvent r2(QEvent::KeyRelease, Qt::Key_M, Qt::NoModifier);
                    QKeyEvent r3(QEvent::KeyRelease, Qt::Key_Return, Qt::NoModifier);
                    QCoreApplication::sendEvent(render_window, &r1);
                    QCoreApplication::sendEvent(render_window, &r2);
                    QCoreApplication::sendEvent(render_window, &r3);
                }
            }
            if (!s_sc_captured && s_sc_ticks >= target_ticks && render_window) {
                s_sc_captured = true;
                LOG_INFO(Frontend, "AutoScreenshot: Capturing screenshot to {} at {:.1f} FPS", sc_path.toStdString(), display_fps);
                render_window->CaptureScreenshot(sc_path);
            }
        }
        if (s_sc_captured) {
            if (++s_post_sc_ticks >= 6) {
                LOG_INFO(Frontend, "AutoScreenshot: Done, exiting.");
                std::_Exit(0);
            }
        }
    }
}


void MainWindow::ApplyDynamicSettingChange(bool resize_framebuffer) {
    Settings::UpdateGPUAccuracy();
    const bool is_running = QtCommon::system && QtCommon::system->IsPoweredOn();
    if (is_running) {
        if (resize_framebuffer) {
            Settings::RequestResolutionUpdate();
        }
        QtCommon::system->ApplySettings();
        if (resize_framebuffer && render_window) {
            render_window->OnFramebufferSizeChanged();
        } else {
            QtCommon::system->GPU().RefreshPresent();
        }
    } else {
        Settings::UpdateRescalingInfo();
    }
    UpdateStatusButtons();
    ConfigurationShared::ReloadAllActiveWidgets();

    // Debounce synchronous INI disk writes (350ms) so rapid live HUD/hotkey adjustments have 0ms UI lag
    static QTimer* s_save_debounce_timer = nullptr;
    if (!s_save_debounce_timer) {
        s_save_debounce_timer = new QTimer(this);
        s_save_debounce_timer->setSingleShot(true);
        connect(s_save_debounce_timer, &QTimer::timeout, this, [this]() {
            std::string per_game_config_name;
            const bool has_per_game_file =
                GetActivePerGameConfigName(current_game_path, last_filename_booted, per_game_config_name);
            if (has_per_game_file) {
                QtConfig per_game_config(per_game_config_name, Config::ConfigType::PerGameConfig, false);
                per_game_config.SaveAllValues();
            } else if (config) {
                if (m_session_backup.is_active) {
                    const bool cur_macro_jit = Settings::values.disable_macro_jit.GetValue();
                    const bool cur_auto_stub = Settings::values.use_auto_stub.GetValue();
                    const bool cur_web_applet = Settings::values.disable_web_applet.GetValue();
                    const bool cur_fma = Settings::values.cpuopt_unsafe_unfuse_fma.GetValue();
                    const bool cur_mmu = Settings::values.cpuopt_unsafe_host_mmu.GetValue();
                    const bool cur_fp = Settings::values.cpuopt_unsafe_reduce_fp_error.GetValue();
                    const bool cur_fpcr = Settings::values.cpuopt_unsafe_ignore_standard_fpcr.GetValue();

                    Settings::values.disable_macro_jit.SetValue(m_session_backup.disable_macro_jit);
                    Settings::values.use_auto_stub.SetValue(m_session_backup.use_auto_stub);
                    Settings::values.disable_web_applet.SetValue(m_session_backup.disable_web_applet);
                    Settings::values.cpuopt_unsafe_unfuse_fma.SetValue(s_extra_session_backup.cpuopt_unsafe_unfuse_fma);
                    Settings::values.cpuopt_unsafe_host_mmu.SetValue(s_extra_session_backup.cpuopt_unsafe_host_mmu);
                    Settings::values.cpuopt_unsafe_reduce_fp_error.SetValue(s_extra_session_backup.cpuopt_unsafe_reduce_fp_error);
                    Settings::values.cpuopt_unsafe_ignore_standard_fpcr.SetValue(s_extra_session_backup.cpuopt_unsafe_ignore_standard_fpcr);

                    config->SaveAllValues();

                    Settings::values.disable_macro_jit.SetValue(cur_macro_jit);
                    Settings::values.use_auto_stub.SetValue(cur_auto_stub);
                    Settings::values.disable_web_applet.SetValue(cur_web_applet);
                    Settings::values.cpuopt_unsafe_unfuse_fma.SetValue(cur_fma);
                    Settings::values.cpuopt_unsafe_host_mmu.SetValue(cur_mmu);
                    Settings::values.cpuopt_unsafe_reduce_fp_error.SetValue(cur_fp);
                    Settings::values.cpuopt_unsafe_ignore_standard_fpcr.SetValue(cur_fpcr);
                } else {
                    config->SaveAllValues();
                }
            }
        });
    }
    s_save_debounce_timer->start(350);
}
void MainWindow::OnDynamicSettingChangedFromUI() {
    Settings::UpdateGPUAccuracy();
    Settings::UpdateRescalingInfo();
    if (QtCommon::system && QtCommon::system->IsPoweredOn()) {
        QtCommon::system->ApplySettings();
    }
    UpdateStatusButtons();
}

QString MainWindow::CleanDisplayString(const QString& str) {
    QString res = str;
    int idx = res.indexOf(QLatin1Char('('));
    if (idx > 0) {
        res = res.left(idx).trimmed();
    }
    return res;
}

void MainWindow::UpdateGPUAccuracyButton() {
    if (!gpu_accuracy_button) return;
    const auto gpu_accuracy = Settings::values.gpu_accuracy.GetValue();
    QString text = GetSettingsEnumLabel(this, gpu_accuracy);
    if (text.isEmpty()) {
        text = StormLang(QStringLiteral("Нормальный"), QStringLiteral("Normal"));
    }

    gpu_accuracy_button->setIcon(StormIcons::Get(StormIcons::IconId::GpuAccuracy, 15));
    gpu_accuracy_button->setText(StormLangStorm11(
        QStringLiteral("ГПУ: %1"), QStringLiteral("GPU: %1"), QStringLiteral("GPU: %1"), QStringLiteral("GPU : %1"),
        QStringLiteral("GPU: %1"), QStringLiteral("GPU: %1"), QStringLiteral("GPU: %1"), QStringLiteral("GPU: %1"),
        QStringLiteral("GPU: %1"), QStringLiteral("GPU: %1"), QStringLiteral("GPU: %1")).arg(text));

    gpu_accuracy_button->setChecked(gpu_accuracy != Settings::GpuAccuracy::Low);
    gpu_accuracy_button->setToolTip(StormLang(
        QStringLiteral("Точность вычислений GPU (в Ryujinx: GPU Buffer Reads).\n«Быстрый/Нормальный» - расслабленная синхронизация буферов для максимального FPS.\n«Высокая» - попиксельная точность FP32 и строгие барьеры обратной связи буферов, исправляет темные текстуры и графические артефакты."),
        QStringLiteral("GPU Calculation Accuracy (Ryujinx equivalent: GPU Buffer Reads).\n'Normal/Fast' uses relaxed buffer sync for higher FPS.\n'High' enforces strict FP32 precision and memory feedback barriers, fixing missing lighting and black textures."),
        QStringLiteral("GPU-Berechnungsgenauigkeit (in Ryujinx: GPU Buffer Reads).\n'Schnell' für maximale FPS.\n'Hoch' erzwingt strikte FP32-Präzision und Barrieren."),
        QStringLiteral("Précision de calcul du GPU (équivalent Ryujinx : GPU Buffer Reads).\n'Rapide' pour FPS maximal.\n'Élevée' applique la précision stricte FP32."),
        QStringLiteral("GPU 计算精度（在 Ryujinx 中为 GPU Buffer Reads）。\n“快速”使用宽松缓冲区同步以获得最高帧率。\n“高精度”强制使用严格的 FP32 精度和内存屏障。"),
        QStringLiteral("GPU計算精度（RyujinxにおけるGPU Buffer Reads）。\n「高速」はバッファ同期を緩和して最高FPSを実現。\n「高精度」は厳密なFP32精度とメモリバリアを強制。")));
    ScheduleStatusBarResponsiveUpdate();
}

void MainWindow::UpdateDockedButton() {
    if (!dock_status_button) return;
    const auto console_mode = Settings::values.use_docked_mode.GetValue();
    dock_status_button->setChecked(Settings::IsDockedMode());
    dock_status_button->setIcon(StormIcons::Get(
        console_mode == Settings::ConsoleMode::Docked ? StormIcons::IconId::Docked : StormIcons::IconId::Handheld, 15));
    const QString mode_text = (console_mode == Settings::ConsoleMode::Docked)
        ? StormLangStorm11(QStringLiteral("В доке"), QStringLiteral("Docked"), QStringLiteral("Gedockt"), QStringLiteral("Sur socle"),
                           QStringLiteral("底座模式"), QStringLiteral("독 모드"), QStringLiteral("ドックモード"), QStringLiteral("En base"),
                           QStringLiteral("In dock"), QStringLiteral("Na base"), QStringLiteral("डॉक मोड"))
        : StormLangStorm11(QStringLiteral("Портативный"), QStringLiteral("Handheld"), QStringLiteral("Handheld"), QStringLiteral("Portable"),
                           QStringLiteral("掌机模式"), QStringLiteral("휴대 모드"), QStringLiteral("携帯モード"), QStringLiteral("Portátil"),
                           QStringLiteral("Portatile"), QStringLiteral("Portátil"), QStringLiteral("हैंडहेल्ड"));
    dock_status_button->setText(mode_text);
    ScheduleStatusBarResponsiveUpdate();
}

void MainWindow::UpdateAPIText() {
    if (!renderer_status_button) return;
    renderer_status_button->setToolTip(StormLang(
        QStringLiteral("Графический API и конвейер (в Ryujinx: Multi-Thread Rendering / Async GPU).\nVulkan обеспечивает минимальные задержки драйвера и многопоточную подачу команд."),
        QStringLiteral("Graphics API and Pipeline (Ryujinx equivalent: Multi-Thread Rendering / Async GPU).\nVulkan provides low driver overhead and multi-threaded command dispatch."),
        QStringLiteral("Grafik-API und Pipeline (in Ryujinx: Multi-Thread Rendering).\nVulkan bietet geringen Treiber-Overhead."),
        QStringLiteral("API graphique et pipeline (équivalent Ryujinx : Multi-Thread Rendering).\nVulkan offre un faible temps de traitement pilote."),
        QStringLiteral("图形 API 与管线（在 Ryujinx 中为 Multi-Thread Rendering）。\nVulkan 提供低驱动开销和多线程命令提交。"),
        QStringLiteral("グラフィックスAPIとパイプライン（RyujinxにおけるMulti-Thread Rendering）。\nVulkanは低オーバーヘッドとマルチスレッド描画を提供。")));
    const auto api = Settings::values.renderer_backend.GetValue();
    renderer_status_button->setIcon(StormIcons::Get(
        api == Settings::RendererBackend::Vulkan ? StormIcons::IconId::Vulkan : StormIcons::IconId::OpenGL, 15));
    QString api_text;
    switch (api) {
    case Settings::RendererBackend::Vulkan:       api_text = QStringLiteral("Vulkan"); break;
    case Settings::RendererBackend::OpenGL_GLSL:  api_text = QStringLiteral("OpenGL GLSL"); break;
    case Settings::RendererBackend::OpenGL_SPIRV: api_text = QStringLiteral("OpenGL SPIR-V"); break;
    case Settings::RendererBackend::OpenGL_GLASM: api_text = QStringLiteral("OpenGL GLASM"); break;
    case Settings::RendererBackend::Null:         api_text = QStringLiteral("Null"); break;
    default:                                      api_text = QStringLiteral("Vulkan"); break;
    }
    renderer_status_button->setText(api_text);
    ScheduleStatusBarResponsiveUpdate();
}

void MainWindow::UpdateShaderText() {
    if (!shader_status_button) return;
    const int idx = Settings::values.post_processing_shader.GetValue();
    const QString short_name = StormShaders::GetLocalizedShortName(idx);
    shader_status_button->setChecked(idx > 0);
    shader_status_button->setIcon(StormIcons::Get(StormIcons::IconId::TabShaders, 15));
    shader_status_button->setText(StormLangStorm11(
        QStringLiteral("Шейдер: %1"), QStringLiteral("Shader: %1"), QStringLiteral("Shader: %1"), QStringLiteral("Shader : %1"),
        QStringLiteral("着色器: %1"), QStringLiteral("셰이더: %1"), QStringLiteral("シェーダー: %1"), QStringLiteral("Sombreador: %1"),
        QStringLiteral("Shader: %1"), QStringLiteral("Shader: %1"), QStringLiteral("शेडर: %1")).arg(short_name));

    const auto& cat = StormShaders::GetRetroArchShaderCatalog();
    const int safe_idx = std::clamp(idx, 0, static_cast<int>(cat.size()) - 1);
    const QString full_name = StormShaders::GetLocalizedName(cat[static_cast<std::size_t>(safe_idx)]);
    shader_status_button->setToolTip(StormLang(
        QStringLiteral("Шейдер постобработки (RetroArch): %1\nНажмите для быстрого поиска и динамического переключения на лету"),
        QStringLiteral("Post-Processing Shader (RetroArch): %1\nClick for fast search and real-time switching"),
        QStringLiteral("Post-Processing-Shader (RetroArch): %1\nKlicken für Schnellsuche und Echtzeit-Wechsel"),
        QStringLiteral("Shader de post-traitement (RetroArch) : %1\nCliquer pour rechercher et changer en temps réel"),
        QStringLiteral("后处理着色器 (RetroArch)：%1\n点击快速搜索并实时动态切换"),
        QStringLiteral("ポストプロセスシェーダー (RetroArch): %1\nクリックして高速検索とリアルタイム切り替え"),
        QStringLiteral("مظلل المعالجة اللاحقة (RetroArch): %1\nانقر للبحث السريع والتبديل الفوري"),
        QStringLiteral("Sombreador de postprocesado (RetroArch): %1\nHaz clic para buscar y cambiar en tiempo real")
    ).arg(full_name));
    ScheduleStatusBarResponsiveUpdate();
}

void MainWindow::UpdateFilterText() {
    if (!filter_status_button) return;
    const auto filter = Settings::values.scaling_filter.GetValue();
    QString filter_text;
    switch (filter) {
    case Settings::ScalingFilter::NearestNeighbor:
        filter_text = StormLang(QStringLiteral("Ближайший"), QStringLiteral("Nearest"), QStringLiteral("Nächster"), QStringLiteral("Plus proche"), QStringLiteral("最近邻"), QStringLiteral("最近傍"));
        break;
    case Settings::ScalingFilter::Bilinear:
        filter_text = StormLang(QStringLiteral("Билинейный"), QStringLiteral("Bilinear"), QStringLiteral("Bilinear"), QStringLiteral("Bilinéaire"), QStringLiteral("双线性"), QStringLiteral("バイリニア"));
        break;
    case Settings::ScalingFilter::Bicubic:
        filter_text = StormLang(QStringLiteral("Бикубический"), QStringLiteral("Bicubic"), QStringLiteral("Bikubisch"), QStringLiteral("Bicubique"), QStringLiteral("双三次"), QStringLiteral("バイキュービック"));
        break;
    case Settings::ScalingFilter::Gaussian:
        filter_text = StormLang(QStringLiteral("Гаусс"), QStringLiteral("Gaussian"), QStringLiteral("Gauß"), QStringLiteral("Gauss"), QStringLiteral("高斯"), QStringLiteral("ガウス"));
        break;
    case Settings::ScalingFilter::Lanczos:
        filter_text = StormLang(QStringLiteral("Ланцош"), QStringLiteral("Lanczos"), QStringLiteral("Lanczos"), QStringLiteral("Lanczos"), QStringLiteral("兰索斯"), QStringLiteral("ランツォシュ"));
        break;
    case Settings::ScalingFilter::ScaleForce:
        filter_text = QStringLiteral("ScaleForce");
        break;
    case Settings::ScalingFilter::Fsr:
        filter_text = QStringLiteral("FSR 2.0");
        break;
    case Settings::ScalingFilter::Fsr3:
        filter_text = QStringLiteral("FSR 3");
        break;
    case Settings::ScalingFilter::Fsr31:
        filter_text = QStringLiteral("FSR 3.1");
        break;
    case Settings::ScalingFilter::Area:
        filter_text = QStringLiteral("Area");
        break;
    case Settings::ScalingFilter::Mmpx:
        filter_text = QStringLiteral("MMPX");
        break;
    case Settings::ScalingFilter::ZeroTangent:
        filter_text = QStringLiteral("Zero-Tangent");
        break;
    case Settings::ScalingFilter::BSpline:
        filter_text = QStringLiteral("B-Spline");
        break;
    case Settings::ScalingFilter::Mitchell:
        filter_text = QStringLiteral("Mitchell");
        break;
    case Settings::ScalingFilter::Spline1:
        filter_text = QStringLiteral("Spline-1");
        break;
    case Settings::ScalingFilter::Sgsr:
        filter_text = QStringLiteral("SGSR");
        break;
    case Settings::ScalingFilter::SgsrEdge:
        filter_text = QStringLiteral("SGSR EdgeDir");
        break;
    case Settings::ScalingFilter::Cas:
        filter_text = QStringLiteral("CAS");
        break;
    case Settings::ScalingFilter::OmniScale:
        filter_text = QStringLiteral("OmniScale");
        break;
    default:
        filter_text = QStringLiteral("FSR");
        break;
    }
    filter_status_button->setChecked(filter != Settings::ScalingFilter::Bilinear);
    filter_status_button->setIcon(StormIcons::Get(StormIcons::IconId::UpscaleFilter, 15));
    filter_status_button->setText(StormLangStorm11(
        QStringLiteral("Фильтр: %1"), QStringLiteral("Filter: %1"), QStringLiteral("Filter: %1"), QStringLiteral("Filtre : %1"),
        QStringLiteral("滤镜: %1"), QStringLiteral("필터: %1"), QStringLiteral("フィルター: %1"), QStringLiteral("Filtro: %1"),
        QStringLiteral("Filtro: %1"), QStringLiteral("Filtro: %1"), QStringLiteral("फ़िल्टर: %1")).arg(filter_text));
    ScheduleStatusBarResponsiveUpdate();
}

void MainWindow::UpdateAAText() {
    if (!aa_status_button) return;
    const auto aa_mode = Settings::values.anti_aliasing.GetValue();
    QString val_text;
    switch (aa_mode) {
    case Settings::AntiAliasing::Fxaa: val_text = QStringLiteral("FXAA"); break;
    case Settings::AntiAliasing::Smaa: val_text = QStringLiteral("SMAA"); break;
    case Settings::AntiAliasing::None:
    default:
        val_text = StormLangStorm11(
            QStringLiteral("Выключено"), QStringLiteral("Off"), QStringLiteral("Aus"), QStringLiteral("Désactivé"),
            QStringLiteral("关闭"), QStringLiteral("끄기"), QStringLiteral("オフ"), QStringLiteral("Desactivado"),
            QStringLiteral("Disattivato"), QStringLiteral("Desativado"), QStringLiteral("बंद"));
        break;
    }
    aa_status_button->setChecked(aa_mode != Settings::AntiAliasing::None);
    aa_status_button->setIcon(StormIcons::Get(StormIcons::IconId::AntiAliasing, 15));
    aa_status_button->setText(StormLangStorm11(
        QStringLiteral("Сглаживание: %1"), QStringLiteral("Anti-aliasing: %1"), QStringLiteral("Kantenglättung: %1"), QStringLiteral("Anticrénelage : %1"),
        QStringLiteral("抗锯齿: %1"), QStringLiteral("안티앨리어싱: %1"), QStringLiteral("アンチエイリアス: %1"), QStringLiteral("Antialiasing: %1"),
        QStringLiteral("Antialiasing: %1"), QStringLiteral("Antialiasing: %1"), QStringLiteral("एंटी-एलियासिंग: %1")).arg(val_text));
    ScheduleStatusBarResponsiveUpdate();
}

void MainWindow::UpdateVolumeUI() {
    if (!volume_button || !volume_slider) return;
    const auto volume_value = static_cast<int>(Settings::values.volume.GetValue());
    volume_slider->setValue(volume_value);
    if (volume_val_label) {
        volume_val_label->setText(StormLangStorm11(
            QStringLiteral("Громкость: %1%"), QStringLiteral("Volume: %1%"), QStringLiteral("Lautstärke: %1%"), QStringLiteral("Volume : %1%"),
            QStringLiteral("音量: %1%"), QStringLiteral("음량: %1%"), QStringLiteral("音量: %1%"), QStringLiteral("Volumen: %1%"),
            QStringLiteral("Volume: %1%"), QStringLiteral("Volume: %1%"), QStringLiteral("वॉल्यूम: %1%")).arg(volume_value));
    }
    if (Settings::values.audio_muted.GetValue()) {
        volume_button->setChecked(false);
        volume_button->setIcon(StormIcons::Get(StormIcons::IconId::VolumeMute, 15));
        volume_button->setText(StormLangStorm11(
            QStringLiteral("Без звука"), QStringLiteral("Muted"), QStringLiteral("Stumm"), QStringLiteral("Muet"),
            QStringLiteral("静音"), QStringLiteral("음소거"), QStringLiteral("消音"), QStringLiteral("Silenciado"),
            QStringLiteral("Muto"), QStringLiteral("Mudo"), QStringLiteral("म्यूट")));
    } else {
        volume_button->setChecked(true);
        volume_button->setIcon(StormIcons::Get(volume_value <= 50 ? StormIcons::IconId::VolumeLow : StormIcons::IconId::VolumeHigh, 15));
        volume_button->setText(QStringLiteral("%1%").arg(volume_value));
    }
    ScheduleStatusBarResponsiveUpdate();
}

void MainWindow::UpdateAspectText() {
    if (!aspect_ratio_button) return;
    QString val_text;
    switch (Settings::values.aspect_ratio.GetValue()) {
    case Settings::AspectRatio::R16_9:
        val_text = QStringLiteral("16:9");
        break;
    case Settings::AspectRatio::R4_3:
        val_text = QStringLiteral("4:3");
        break;
    case Settings::AspectRatio::R21_9:
        val_text = QStringLiteral("21:9");
        break;
    case Settings::AspectRatio::R16_10:
        val_text = QStringLiteral("16:10");
        break;
    case Settings::AspectRatio::Stretch:
        val_text = StormLangStorm11(QStringLiteral("Растянуть"), QStringLiteral("Stretch"), QStringLiteral("Strecken"), QStringLiteral("Étirer"),
                                    QStringLiteral("拉伸"), QStringLiteral("늘리기"), QStringLiteral("引き伸ばし"), QStringLiteral("Estirar"),
                                    QStringLiteral("Allunga"), QStringLiteral("Esticar"), QStringLiteral("खींचें"));
        break;
    case Settings::AspectRatio::R32_9:
        val_text = QStringLiteral("32:9");
        break;
    case Settings::AspectRatio::R1_1:
        val_text = QStringLiteral("1:1");
        break;
    case Settings::AspectRatio::R3_2:
        val_text = QStringLiteral("3:2");
        break;
    case Settings::AspectRatio::R5_4:
        val_text = QStringLiteral("5:4");
        break;
    case Settings::AspectRatio::R18_9:
        val_text = QStringLiteral("18:9");
        break;
    case Settings::AspectRatio::R19_5_9:
        val_text = QStringLiteral("19.5:9");
        break;
    case Settings::AspectRatio::R20_9:
        val_text = QStringLiteral("20:9");
        break;
    case Settings::AspectRatio::R21_10:
        val_text = QStringLiteral("21:10");
        break;
    case Settings::AspectRatio::R24_10:
        val_text = QStringLiteral("24:10");
        break;
    case Settings::AspectRatio::R32_10:
        val_text = QStringLiteral("32:10");
        break;
    case Settings::AspectRatio::R48_9:
        val_text = QStringLiteral("48:9");
        break;
    case Settings::AspectRatio::Auto_Window:
        val_text = StormLangStorm11(QStringLiteral("Авто окно"), QStringLiteral("Auto window"), QStringLiteral("Automatisches Fenster"), QStringLiteral("Fenêtre auto"),
                                    QStringLiteral("自动窗口"), QStringLiteral("자동 창"), QStringLiteral("自動ウィンドウ"), QStringLiteral("Ventana automática"),
                                    QStringLiteral("Finestra automatica"), QStringLiteral("Janela automática"), QStringLiteral("ऑटो विंडो"));
        break;
    default:
        val_text = QStringLiteral("16:9");
        break;
    }
    aspect_ratio_button->setIcon(StormIcons::Get(StormIcons::IconId::ViewGrid, 15));
    aspect_ratio_button->setText(StormLangStorm11(
        QStringLiteral("Соотношение: %1"), QStringLiteral("Aspect ratio: %1"), QStringLiteral("Seitenverhältnis: %1"), QStringLiteral("Format d'image : %1"),
        QStringLiteral("宽高比: %1"), QStringLiteral("화면 비율: %1"), QStringLiteral("アスペクト比: %1"), QStringLiteral("Relación de aspecto: %1"),
        QStringLiteral("Proporzioni: %1"), QStringLiteral("Proporção: %1"), QStringLiteral("आस्पेक्ट रेशियो: %1")).arg(val_text));
    aspect_ratio_button->setToolTip(StormLang(
        QStringLiteral("Соотношение сторон экрана"),
        QStringLiteral("Screen aspect ratio"),
        QStringLiteral("Bildschirm-Seitenverhältnis"),
        QStringLiteral("Format d'image de l'écran"),
        QStringLiteral("屏幕宽高比"),
        QStringLiteral("画面のアスペクト比")
    ));
    ScheduleStatusBarResponsiveUpdate();
}

void MainWindow::UpdateDmaText() {
    if (!dma_accuracy_button) return;
    const auto default_text = StormLangStorm11(
        QStringLiteral("По умолчанию"), QStringLiteral("Default"), QStringLiteral("Standard"), QStringLiteral("Par défaut"),
        QStringLiteral("默认"), QStringLiteral("기본값"), QStringLiteral("デフォルト"), QStringLiteral("Predeterminado"),
        QStringLiteral("Predefinito"), QStringLiteral("Padrão"), QStringLiteral("डिफ़ॉल्ट"));
    QString val_text = default_text;
    switch (Settings::values.dma_accuracy.GetValue()) {
    case Settings::DmaAccuracy::Normal:
        val_text = StormLangStorm11(QStringLiteral("Нормально"), QStringLiteral("Normal"), QStringLiteral("Normal"), QStringLiteral("Normal"),
                                    QStringLiteral("正常"), QStringLiteral("보통"), QStringLiteral("通常"), QStringLiteral("Normal"),
                                    QStringLiteral("Normale"), QStringLiteral("Normal"), QStringLiteral("सामान्य"));
        break;
    case Settings::DmaAccuracy::Unsafe:
        val_text = StormLangStorm11(QStringLiteral("Небезопасно"), QStringLiteral("Unsafe"), QStringLiteral("Unsicher"), QStringLiteral("Non sécurisé"),
                                    QStringLiteral("不安全"), QStringLiteral("안전하지 않음"), QStringLiteral("非安全"), QStringLiteral("Inseguro"),
                                    QStringLiteral("Non sicuro"), QStringLiteral("Inseguro"), QStringLiteral("असुरक्षित"));
        break;
    case Settings::DmaAccuracy::Safe:
        val_text = StormLangStorm11(QStringLiteral("Безопасно"), QStringLiteral("Safe"), QStringLiteral("Sicher"), QStringLiteral("Sécurisé"),
                                    QStringLiteral("安全"), QStringLiteral("안전"), QStringLiteral("安全"), QStringLiteral("Seguro"),
                                    QStringLiteral("Sicuro"), QStringLiteral("Seguro"), QStringLiteral("सुरक्षित"));
        break;
    case Settings::DmaAccuracy::Default:
    default:
        break;
    }
    dma_accuracy_button->setIcon(StormIcons::Get(StormIcons::IconId::Chip, 15));
    dma_accuracy_button->setText(QStringLiteral("DMA: %1").arg(val_text));
    dma_accuracy_button->setToolTip(StormLang(
        QStringLiteral("Точность Direct Memory Access (DMA)"),
        QStringLiteral("Direct Memory Access (DMA) accuracy"),
        QStringLiteral("Direct Memory Access (DMA)-Genauigkeit"),
        QStringLiteral("Précision Direct Memory Access (DMA)"),
        QStringLiteral("直接内存访问 (DMA) 精度"),
        QStringLiteral("Direct Memory Access (DMA) 精度")
    ));
    ScheduleStatusBarResponsiveUpdate();
}

void MainWindow::UpdateGpuFenceText() {
    if (!gpu_fence_button) return;
    QString val_text = StormLangStorm11(
        QStringLiteral("По умолчанию"), QStringLiteral("Default"), QStringLiteral("Standard"), QStringLiteral("Par défaut"),
        QStringLiteral("默认"), QStringLiteral("기본값"), QStringLiteral("デフォルト"), QStringLiteral("Predeterminado"),
        QStringLiteral("Predefinito"), QStringLiteral("Padrão"), QStringLiteral("डिफ़ॉल्ट"));
    switch (Settings::values.gpu_fence_behavior.GetValue()) {
    case Settings::GpuFenceBehavior::Immediate:
        val_text = StormLangStorm11(QStringLiteral("Немедленно"), QStringLiteral("Immediate"), QStringLiteral("Sofort"), QStringLiteral("Immédiat"),
                                    QStringLiteral("即时"), QStringLiteral("즉시"), QStringLiteral("即時"), QStringLiteral("Inmediato"),
                                    QStringLiteral("Immediato"), QStringLiteral("Imediato"), QStringLiteral("तत्काल"));
        break;
    case Settings::GpuFenceBehavior::Balanced:
        val_text = StormLangStorm11(QStringLiteral("Баланс"), QStringLiteral("Balanced"), QStringLiteral("Ausgewogen"), QStringLiteral("Équilibré"),
                                    QStringLiteral("均衡"), QStringLiteral("균형"), QStringLiteral("バランス"), QStringLiteral("Equilibrado"),
                                    QStringLiteral("Bilanciato"), QStringLiteral("Equilibrado"), QStringLiteral("संतुलित"));
        break;
    case Settings::GpuFenceBehavior::Accurate:
        val_text = StormLangStorm11(QStringLiteral("Точно"), QStringLiteral("Accurate"), QStringLiteral("Genau"), QStringLiteral("Précis"),
                                    QStringLiteral("准确"), QStringLiteral("정확함"), QStringLiteral("正確"), QStringLiteral("Preciso"),
                                    QStringLiteral("Accurato"), QStringLiteral("Preciso"), QStringLiteral("सटीक"));
        break;
    case Settings::GpuFenceBehavior::Strict:
        val_text = StormLangStorm11(QStringLiteral("Строго"), QStringLiteral("Strict"), QStringLiteral("Strikt"), QStringLiteral("Strict"),
                                    QStringLiteral("严格"), QStringLiteral("엄격함"), QStringLiteral("厳格"), QStringLiteral("Estricto"),
                                    QStringLiteral("Rigoroso"), QStringLiteral("Estrito"), QStringLiteral("सख्त"));
        break;
    case Settings::GpuFenceBehavior::Default:
    default:
        break;
    }
    gpu_fence_button->setIcon(StormIcons::Get(StormIcons::IconId::ShieldCheck, 15));
    gpu_fence_button->setText(StormLangStorm11(
        QStringLiteral("Барьеры ГПУ: %1"), QStringLiteral("GPU barriers: %1"), QStringLiteral("GPU-Barrieren: %1"), QStringLiteral("Barrières GPU : %1"),
        QStringLiteral("GPU 栅栏: %1"), QStringLiteral("GPU 배리어: %1"), QStringLiteral("GPU バリア: %1"), QStringLiteral("Barreras GPU: %1"),
        QStringLiteral("Barriere GPU: %1"), QStringLiteral("Barreiras GPU: %1"), QStringLiteral("GPU बैरियर: %1")).arg(val_text));
    gpu_fence_button->setToolTip(StormLang(
        QStringLiteral("Барьеры команд GPU (в Ryujinx: Fast Draw Synchronization).\nСинхронизация команд рендеринга и частоты кадров. «Немедленно/Баланс» снимает задержки ввода; при мерцании полигонов выберите «Точно» или «Строго»."),
        QStringLiteral("GPU Command Barriers (Ryujinx equivalent: Fast Draw Synchronization).\nSynchronizes render commands and frame pacing. 'Immediate/Balanced' cuts input latency; use 'Accurate/Strict' if geometry flickers."),
        QStringLiteral("GPU-Befehlsbarrieren (in Ryujinx: Fast Draw Synchronization).\nSynchronisiert Renderbefehle und Bildfrequenz. Reduziert Eingabelatenz."),
        QStringLiteral("Barrières de commandes GPU (équivalent Ryujinx : Fast Draw Synchronization).\nSynchronise les commandes de rendu et réduit la latence d'entrée."),
        QStringLiteral("GPU 命令栅栏（在 Ryujinx 中为 Fast Draw Synchronization）。\n同步渲染命令与帧同步。降低输入延迟。"),
        QStringLiteral("GPU コマンドバリア（RyujinxにおけるFast Draw Synchronization）。\n描画コマンドとフレームペーシングを同期し入力遅延を低減。")));
    ScheduleStatusBarResponsiveUpdate();
}

void MainWindow::UpdateVramText() {
    if (!vram_mode_button) return;
    QString val_text;
    switch (Settings::values.vram_usage_mode.GetValue()) {
    case Settings::VramUsageMode::Conservative:
        val_text = StormLangStorm11(QStringLiteral("Экономный"), QStringLiteral("Conservative"), QStringLiteral("Sparsam"), QStringLiteral("Économe"),
                                    QStringLiteral("保守"), QStringLiteral("절약"), QStringLiteral("省メモリ"), QStringLiteral("Conservador"),
                                    QStringLiteral("Conservativo"), QStringLiteral("Conservador"), QStringLiteral("किफायती"));
        break;
    case Settings::VramUsageMode::Aggressive:
        val_text = StormLangStorm11(QStringLiteral("Агрессивный"), QStringLiteral("Aggressive"), QStringLiteral("Aggressiv"), QStringLiteral("Agressif"),
                                    QStringLiteral("激进"), QStringLiteral("공격적"), QStringLiteral("アグレッシブ"), QStringLiteral("Agresivo"),
                                    QStringLiteral("Aggressivo"), QStringLiteral("Agressivo"), QStringLiteral("आक्रामक"));
        break;
    case Settings::VramUsageMode::Normal:
    default:
        val_text = StormLangStorm11(QStringLiteral("Нормальный"), QStringLiteral("Normal"), QStringLiteral("Normal"), QStringLiteral("Normal"),
                                    QStringLiteral("正常"), QStringLiteral("보통"), QStringLiteral("通常"), QStringLiteral("Normal"),
                                    QStringLiteral("Normale"), QStringLiteral("Normal"), QStringLiteral("सामान्य"));
        break;
    }
    vram_mode_button->setIcon(StormIcons::Get(StormIcons::IconId::RamChip, 15));
    vram_mode_button->setText(StormLangStorm11(
        QStringLiteral("VRAM: %1"), QStringLiteral("VRAM: %1"), QStringLiteral("VRAM: %1"), QStringLiteral("VRAM : %1"),
        QStringLiteral("显存: %1"), QStringLiteral("VRAM: %1"), QStringLiteral("VRAM: %1"), QStringLiteral("VRAM: %1"),
        QStringLiteral("VRAM: %1"), QStringLiteral("VRAM: %1"), QStringLiteral("VRAM: %1")).arg(val_text));
    vram_mode_button->setToolTip(StormLang(
        QStringLiteral("Режим использования видеопамяти (VRAM)\n• Экономный: жесткое ограничение VRAM\n• Нормальный: полное выделение физической VRAM с резервом для ОС\n• Агрессивный: 100% мощности и физической памяти видеокарты без ограничений"),
        QStringLiteral("Video Memory (VRAM) usage mode\n• Conservative: strict VRAM limit\n• Normal: full physical VRAM allocation with OS reserve\n• Aggressive: 100% GPU memory allocation without limits"),
        QStringLiteral("Videospeicher (VRAM)-Nutzungsmodus\n• Sparsam: striktes VRAM-Limit\n• Normal: volle physische VRAM-Zuweisung mit OS-Reserve\n• Aggressiv: 100% GPU-Speicherzuweisung ohne Einschränkungen"),
        QStringLiteral("Mode d'utilisation de la mémoire vidéo (VRAM)\n• Économe : limite stricte de VRAM\n• Normal : allocation complète avec réserve pour l'OS\n• Agressif : 100% de la puissance et de la mémoire sans limites"),
        QStringLiteral("显存 (VRAM) 使用模式\n• 保守: 严格限制显存使用\n• 正常: 完整分配物理显存并保留系统冗余\n• 激进: 无限制榨干 100% 显存性能"),
        QStringLiteral("ビデオメモリ (VRAM) 使用モード\n• 省メモリ: 厳格なVRAM制限\n• 通常: OS用の予約を確保しつつ全物理VRAMを割り当て\n• アグレッシブ: 制限なしで100%のGPUメモリパワーを使用")
    ));
    ScheduleStatusBarResponsiveUpdate();
}

void MainWindow::UpdateAnisotropyText() {
    if (!anisotropy_button) return;
    QString val_text = StormLangStorm11(QStringLiteral("Авто"), QStringLiteral("Auto"), QStringLiteral("Auto"), QStringLiteral("Auto"),
                                        QStringLiteral("自动"), QStringLiteral("자동"), QStringLiteral("自動"), QStringLiteral("Auto"),
                                        QStringLiteral("Auto"), QStringLiteral("Auto"), QStringLiteral("ऑटो"));
    switch (Settings::values.max_anisotropy.GetValue()) {
    case Settings::AnisotropyMode::Default:
        val_text = StormLangStorm11(QStringLiteral("По умолчанию"), QStringLiteral("Default"), QStringLiteral("Standard"), QStringLiteral("Par défaut"),
                                    QStringLiteral("默认"), QStringLiteral("기본값"), QStringLiteral("デフォルト"), QStringLiteral("Predeterminado"),
                                    QStringLiteral("Predefinito"), QStringLiteral("Padrão"), QStringLiteral("डिफ़ॉल्ट"));
        break;
    case Settings::AnisotropyMode::X2: val_text = QStringLiteral("2x"); break;
    case Settings::AnisotropyMode::X4: val_text = QStringLiteral("4x"); break;
    case Settings::AnisotropyMode::X8: val_text = QStringLiteral("8x"); break;
    case Settings::AnisotropyMode::X16: val_text = QStringLiteral("16x"); break;
    case Settings::AnisotropyMode::X32: val_text = QStringLiteral("32x"); break;
    case Settings::AnisotropyMode::X64: val_text = QStringLiteral("64x"); break;
    case Settings::AnisotropyMode::None:
        val_text = StormLangStorm11(QStringLiteral("Выключено"), QStringLiteral("Off"), QStringLiteral("Aus"), QStringLiteral("Désactivé"),
                                    QStringLiteral("关闭"), QStringLiteral("끄기"), QStringLiteral("オフ"), QStringLiteral("Desactivado"),
                                    QStringLiteral("Disattivato"), QStringLiteral("Desativado"), QStringLiteral("बंद"));
        break;
    case Settings::AnisotropyMode::Automatic:
    default:
        break;
    }
    anisotropy_button->setIcon(StormIcons::Get(StormIcons::IconId::CatGraphics, 15));
    anisotropy_button->setText(StormLangStorm11(
        QStringLiteral("Анизотропия: %1"), QStringLiteral("Anisotropy: %1"), QStringLiteral("Anisotropie: %1"), QStringLiteral("Anisotropie : %1"),
        QStringLiteral("各向异性: %1"), QStringLiteral("이방성: %1"), QStringLiteral("異方性: %1"), QStringLiteral("Anisotropía: %1"),
        QStringLiteral("Anisotropia: %1"), QStringLiteral("Anisotropia: %1"), QStringLiteral("एनिसोट्रॉपी: %1")).arg(val_text));
    ScheduleStatusBarResponsiveUpdate();
}

void MainWindow::UpdateAstcDecodeText() {
    if (!astc_decode_button) return;
    QString val_text = StormLangStorm11(
        QStringLiteral("ЦП асинхронно"), QStringLiteral("CPU asynchronous"), QStringLiteral("CPU asynchron"), QStringLiteral("CPU asynchrone"),
        QStringLiteral("CPU 异步"), QStringLiteral("CPU 비동기"), QStringLiteral("CPU 非同期"), QStringLiteral("CPU asíncrono"),
        QStringLiteral("CPU asincrono"), QStringLiteral("CPU assíncrono"), QStringLiteral("CPU एसिंक"));
    switch (Settings::values.accelerate_astc.GetValue()) {
    case Settings::AstcDecodeMode::CpuAsynchronous:
        break;
    case Settings::AstcDecodeMode::Cpu:
        val_text = StormLang(QStringLiteral("ЦП"), QStringLiteral("CPU"));
        break;
    case Settings::AstcDecodeMode::Gpu:
        val_text = StormLang(QStringLiteral("ГПУ"), QStringLiteral("GPU"));
        break;
    case Settings::AstcDecodeMode::Hybrid:
        val_text = StormLangStorm11(QStringLiteral("Гибрид"), QStringLiteral("Hybrid"), QStringLiteral("Hybrid"), QStringLiteral("Hybride"),
                                    QStringLiteral("混合"), QStringLiteral("하이브리드"), QStringLiteral("ハイブリッド"), QStringLiteral("Híbrido"),
                                    QStringLiteral("Ibrido"), QStringLiteral("Híbrido"), QStringLiteral("हाइब्रिड"));
        break;
    }
    astc_decode_button->setIcon(StormIcons::Get(StormIcons::IconId::AstcDecode, 15));
    astc_decode_button->setText(StormLangStorm11(
        QStringLiteral("ASTC декодер: %1"), QStringLiteral("ASTC decoder: %1"), QStringLiteral("ASTC-Decoder: %1"), QStringLiteral("Décodeur ASTC : %1"),
        QStringLiteral("ASTC 解码器: %1"), QStringLiteral("ASTC 디코더: %1"), QStringLiteral("ASTC デコーダー: %1"), QStringLiteral("Decodificador ASTC: %1"),
        QStringLiteral("Decoder ASTC: %1"), QStringLiteral("Decodificador ASTC: %1"), QStringLiteral("ASTC डिकोडर: %1")).arg(val_text));
    ScheduleStatusBarResponsiveUpdate();
}

void MainWindow::UpdateAstcRecompressText() {
    if (!astc_recompress_button) return;
    QString val_text = StormLangStorm11(
        QStringLiteral("Без сжатия"), QStringLiteral("Uncompressed"), QStringLiteral("Unkomprimiert"), QStringLiteral("Non compressé"),
        QStringLiteral("未压缩"), QStringLiteral("비압축"), QStringLiteral("非圧縮"), QStringLiteral("Sin compresión"),
        QStringLiteral("Non compresso"), QStringLiteral("Sem compressão"), QStringLiteral("असंपीड़ित"));
    switch (Settings::values.astc_recompression.GetValue()) {
    case Settings::AstcRecompression::Uncompressed: break;
    case Settings::AstcRecompression::Bc1: val_text = QStringLiteral("BC1"); break;
    case Settings::AstcRecompression::Bc3: val_text = QStringLiteral("BC3"); break;
    case Settings::AstcRecompression::Bc5: val_text = QStringLiteral("BC5"); break;
    }
    astc_recompress_button->setIcon(StormIcons::Get(StormIcons::IconId::AstcRecompress, 15));
    astc_recompress_button->setText(StormLangStorm11(
        QStringLiteral("Пересжатие ASTC: %1"), QStringLiteral("ASTC recompression: %1"), QStringLiteral("ASTC-Rekompression: %1"), QStringLiteral("Recompression ASTC : %1"),
        QStringLiteral("ASTC 重压缩: %1"), QStringLiteral("ASTC 재압축: %1"), QStringLiteral("ASTC 再圧縮: %1"), QStringLiteral("Recompresión ASTC: %1"),
        QStringLiteral("Ricompressione ASTC: %1"), QStringLiteral("Recompressão ASTC: %1"), QStringLiteral("ASTC रीकंप्रेशन: %1")).arg(val_text));
    ScheduleStatusBarResponsiveUpdate();
}

void MainWindow::UpdateResScaleText() {
    if (!res_scale_button) return;
    const bool is_docked = Settings::values.use_docked_mode.GetValue() == Settings::ConsoleMode::Docked;
    QString val_text = QStringLiteral("1X");
    switch (Settings::values.resolution_setup.GetValue()) {
    case Settings::ResolutionSetup::Res1_4X: val_text = is_docked ? QStringLiteral("0.25X (270p)") : QStringLiteral("0.25X (180p)"); break;
    case Settings::ResolutionSetup::Res1_2X: val_text = is_docked ? QStringLiteral("0.5X (540p)") : QStringLiteral("0.5X (360p)"); break;
    case Settings::ResolutionSetup::Res3_4X: val_text = is_docked ? QStringLiteral("0.75X (810p)") : QStringLiteral("0.75X (540p)"); break;
    case Settings::ResolutionSetup::Res1X: val_text = is_docked ? QStringLiteral("1X (1080p)") : QStringLiteral("1X (720p)"); break;
    case Settings::ResolutionSetup::Res5_4X: val_text = is_docked ? QStringLiteral("1.25X (1350p)") : QStringLiteral("1.25X (900p)"); break;
    case Settings::ResolutionSetup::Res3_2X: val_text = is_docked ? QStringLiteral("1.5X (1620p)") : QStringLiteral("1.5X (1080p)"); break;
    case Settings::ResolutionSetup::Res2X: val_text = is_docked ? QStringLiteral("2X (4K)") : QStringLiteral("2X (2K)"); break;
    case Settings::ResolutionSetup::Res3X: val_text = is_docked ? QStringLiteral("3X (6K)") : QStringLiteral("3X (4K)"); break;
    case Settings::ResolutionSetup::Res4X: val_text = is_docked ? QStringLiteral("4X (8K)") : QStringLiteral("4X (2880p)"); break;
    case Settings::ResolutionSetup::Res5X: val_text = is_docked ? QStringLiteral("5X (5400p)") : QStringLiteral("5X (3600p)"); break;
    case Settings::ResolutionSetup::Res6X: val_text = is_docked ? QStringLiteral("6X (6480p)") : QStringLiteral("6X (4320p)"); break;
    case Settings::ResolutionSetup::Res7X: val_text = is_docked ? QStringLiteral("7X (7560p)") : QStringLiteral("7X (5040p)"); break;
    case Settings::ResolutionSetup::Res8X: val_text = is_docked ? QStringLiteral("8X (8640p)") : QStringLiteral("8X (5760p)"); break;
    default: break;
    }
    res_scale_button->setIcon(StormIcons::Get(StormIcons::IconId::ResolutionScale, 15));
    res_scale_button->setText(val_text);
    ScheduleStatusBarResponsiveUpdate();
}

void MainWindow::UpdateAddonsStatusButton(u64 title_id, const QString& game_name) {
    if (!addons_status_button) return;
    addons_status_button->setIcon(StormIcons::Get(StormIcons::IconId::Mods, 15));
    if (title_id != 0) {
        m_current_addons_title_id = title_id;
    }
    if (!game_name.isEmpty()) {
        m_current_addons_game_name = game_name;
    }
    if (m_current_addons_title_id == 0) {
        addons_status_button->setText(StormLangStorm11(
            QStringLiteral("Моды: 0"), QStringLiteral("Mods: 0"), QStringLiteral("Mods: 0"), QStringLiteral("Mods : 0"),
            QStringLiteral("模组: 0"), QStringLiteral("모드: 0"), QStringLiteral("Mod: 0"), QStringLiteral("Mods: 0"),
            QStringLiteral("Mod: 0"), QStringLiteral("Mods: 0"), QStringLiteral("मॉड्स: 0")));
        StormDesign::ApplyDynamicProperty(addons_status_button, "stormStatusState", QString{});
        addons_status_button->setToolTip(StormLang(
            QStringLiteral("Выберите или запустите игру для просмотра дополнений"),
            QStringLiteral("Select or launch a game to view add-ons"),
            QStringLiteral("Spiel auswählen oder starten, um Add-ons anzuzeigen"),
            QStringLiteral("Sélectionnez ou lancez un jeu pour voir les extensions"),
            QStringLiteral("选择或启动游戏以查看附加组件"),
            QStringLiteral("ゲームを選択または起動してアドオンを表示")
        ));
        UpdateGameFixStatusButton();
        return;
    }

    const u64 cur_tid = m_current_addons_title_id;
    const QString cur_name = m_current_addons_game_name;
    const std::string cur_path = m_current_addons_game_path;

    auto apply_button_style = [this, cur_tid, cur_name](int file_dlc_count, int tinfoil_dlc_count) {
        if (m_current_addons_title_id != cur_tid) return;
        const QString dlc_display_text = QStringLiteral("%1 / %2").arg(file_dlc_count).arg(tinfoil_dlc_count);
        addons_status_button->setText(StormLangStorm11(
            QStringLiteral("Моды: %1"), QStringLiteral("Mods: %1"), QStringLiteral("Mods: %1"), QStringLiteral("Mods : %1"),
            QStringLiteral("模组: %1"), QStringLiteral("모드: %1"), QStringLiteral("Mod: %1"), QStringLiteral("Mods: %1"),
            QStringLiteral("Mod: %1"), QStringLiteral("Mods: %1"), QStringLiteral("मॉड्स: %1")).arg(dlc_display_text));

        if (file_dlc_count >= tinfoil_dlc_count && (file_dlc_count > 0 || tinfoil_dlc_count > 0)) {
            StormDesign::ApplyDynamicProperty(addons_status_button, "stormStatusState",
                                              QStringLiteral("ok"));
        } else if (file_dlc_count < tinfoil_dlc_count) {
            StormDesign::ApplyDynamicProperty(addons_status_button, "stormStatusState",
                                              QStringLiteral("missing"));
        } else {
            StormDesign::ApplyDynamicProperty(addons_status_button, "stormStatusState", QString{});
        }

        addons_status_button->setToolTip(StormLang(
            QStringLiteral("Дополнения (DLC):\n• В файле игры: %1\n• В базе Tinfoil: %2\nИгра: %3 (ID: 0x%4)\n\nНажмите для просмотра подробного списка всех дополнений и модов"),
            QStringLiteral("Add-ons (DLC):\n• In game file: %1\n• In Tinfoil database: %2\nGame: %3 (ID: 0x%4)\n\nClick to view full list of add-ons and mods"),
            QStringLiteral("Add-ons (DLC):\n• In Spieledatei: %1\n• In Tinfoil-Datenbank: %2\nSpiel: %3 (ID: 0x%4)\n\nKlicken für vollständige Liste aller Add-ons und Mods"),
            QStringLiteral("Extensions (DLC) :\n• Dans le fichier du jeu : %1\n• Dans la base Tinfoil : %2\nJeu : %3 (ID : 0x%4)\n\nCliquer pour voir la liste complète des extensions et mods"),
            QStringLiteral("附加组件 (DLC):\n• 游戏文件中: %1\n• Tinfoil 数据库中: %2\n游戏: %3 (ID: 0x%4)\n\n点击查看所有附加组件和模组详细列表"),
            QStringLiteral("アドオン (DLC):\n• ゲームファイル内: %1\n• Tinfoil データベース内: %2\nゲーム: %3 (ID: 0x%4)\n\nクリックしてすべてのアドオンとModの詳細リストを表示")
        ).arg(file_dlc_count)
         .arg(tinfoil_dlc_count)
         .arg(cur_name.isEmpty() ? StormLang(QStringLiteral("игре"), QStringLiteral("game"), QStringLiteral("Spiel"), QStringLiteral("jeu"), QStringLiteral("游戏"), QStringLiteral("ゲーム")) : cur_name,
              QStringLiteral("%1").arg(cur_tid, 16, 16, QLatin1Char('0')).toUpper()));
        ScheduleStatusBarResponsiveUpdate();
    };

    {
        std::lock_guard<std::mutex> lock(m_addons_cache_mutex);
        auto it = m_addons_dlc_cache.find(cur_tid);
        if (it != m_addons_dlc_cache.end()) {
            apply_button_style(it->second.first, it->second.second);
            return;
        }
    }

    // Show quick status immediately without blocking
    addons_status_button->setText(StormLangStorm11(
        QStringLiteral("Моды: ..."), QStringLiteral("Mods: ..."), QStringLiteral("Mods: ..."), QStringLiteral("Mods : ..."),
        QStringLiteral("模组: ..."), QStringLiteral("모드: ..."), QStringLiteral("Mod: ..."), QStringLiteral("Mods: ..."),
        QStringLiteral("Mod: ..."), QStringLiteral("Mods: ..."), QStringLiteral("मॉड्स: ...")));

    // A-13: compute on an owned ThreadWorker with stop/generation guards and QPointer
    // instead of spawning a detached std::thread holding raw `this`.
    if (m_addons_stop.load(std::memory_order_acquire) || m_is_closing_window) {
        UpdateGameFixStatusButton();
        return;
    }
    if (!m_addons_worker) {
        m_addons_worker.reset(
            new Common::ThreadWorker(1, "AddonsScan", {}, Common::ThreadPlacement::Background));
    }
    const u64 scan_gen = ++m_addons_scan_gen;
    QPointer<MainWindow> safe_this(this);
    m_addons_worker->QueueWork([this, safe_this, scan_gen, cur_tid, cur_name, cur_path,
                                apply_button_style]() {
        const auto is_stale = [this, scan_gen]() {
            return m_addons_stop.load(std::memory_order_acquire) ||
                   scan_gen != m_addons_scan_gen.load(std::memory_order_acquire);
        };
        if (is_stale()) {
            return;
        }

        std::set<u64> seen_dlc_ids;

        if (QtCommon::system) {
            const auto aoc_data = QtCommon::system->GetContentProvider().ListEntriesFilter(
                FileSys::TitleType::AOC, FileSys::ContentRecordType::Data);
            for (const auto& entry : aoc_data) {
                if ((entry.title_id & 0xFFFFFFFFFFFFF000) == (cur_tid & 0xFFFFFFFFFFFFF000) ||
                    (entry.title_id >= cur_tid + 1 && entry.title_id < cur_tid + 0x2000)) {
                    seen_dlc_ids.insert(entry.title_id);
                }
            }

            const FileSys::PatchManager patch_manager(cur_tid, QtCommon::system->GetFileSystemController(), QtCommon::system->GetContentProvider());
            const auto patches = patch_manager.GetPatches();
            for (const auto& patch : patches) {
                if (patch.type == FileSys::PatchType::DLC) {
                    const QStringList dlc_indices = QString::fromStdString(patch.version).split(QLatin1Char(','), Qt::SkipEmptyParts);
                    for (const auto& idx_str : dlc_indices) {
                        const u32 idx_val = idx_str.trimmed().toUInt();
                        const u64 generated_tid = (cur_tid & 0xFFFFFFFFFFFFF000) | (idx_val > 0 ? (0x1000 | (idx_val & 0x7FF)) : 0x1001);
                        seen_dlc_ids.insert(generated_tid);
                    }
                    if (dlc_indices.isEmpty()) {
                        seen_dlc_ids.insert((cur_tid & 0xFFFFFFFFFFFFF000) | 0x1001);
                    }
                }
            }
        }

        if (is_stale()) {
            return;
        }

        if (!cur_path.empty()) {
            static const QRegularExpression fn_dlc_tag{QStringLiteral(R"((\+|\b)([0-9]+)D(?:LC)?(?:\b|\)))"), QRegularExpression::CaseInsensitiveOption};
            const auto dm = fn_dlc_tag.match(QString::fromStdString(cur_path));
            if (dm.hasMatch() && dm.hasCaptured(2)) {
                const int tag_count = dm.captured(2).toInt();
                for (int i = 1; i <= tag_count; ++i) {
                    seen_dlc_ids.insert((cur_tid & 0xFFFFFFFFFFFFF000) | (0x1000 + i));
                }
            }
            if (seen_dlc_ids.empty() && QtCommon::vfs) {
                const auto game_vfs = Core::GetGameFileFromPath(QtCommon::vfs, cur_path);
                if (game_vfs) {
                    const auto nsp = std::make_shared<FileSys::NSP>(game_vfs);
                    if (nsp && nsp->GetStatus() == Loader::ResultStatus::Success) {
                        for (const auto& [nca_tid, nca_map] : nsp->GetNCAs()) {
                            if (((nca_tid & 0xFFFFFFFFFFFFF000) == (cur_tid & 0xFFFFFFFFFFFFF000) ||
                                 (nca_tid >= cur_tid + 1 && nca_tid < cur_tid + 0x2000)) &&
                                 nca_tid != cur_tid && (nca_tid & 0x800) == 0) {
                                seen_dlc_ids.insert(nca_tid);
                            }
                        }
                    }
                }
            }
        }

        if (is_stale()) {
            return;
        }

        const int file_dlc_count = static_cast<int>(seen_dlc_ids.size());
        TitleDB::TitleDatabase::Instance().WaitLoaded(std::chrono::milliseconds(3000));
        if (is_stale()) {
            return;
        }
        const int tinfoil_dlc_count = TitleDB::TitleDatabase::Instance().GetDlcCount(cur_tid);

        {
            std::lock_guard<std::mutex> lock(m_addons_cache_mutex);
            m_addons_dlc_cache[cur_tid] = {file_dlc_count, tinfoil_dlc_count};
        }

        QMetaObject::invokeMethod(
            this,
            [safe_this, scan_gen, apply_button_style, file_dlc_count, tinfoil_dlc_count]() {
                if (!safe_this ||
                    scan_gen != safe_this->m_addons_scan_gen.load(std::memory_order_acquire)) {
                    return;
                }
                apply_button_style(file_dlc_count, tinfoil_dlc_count);
            },
            Qt::QueuedConnection);
    });
    UpdateGameFixStatusButton();
}

void MainWindow::UpdateGameFixStatusButton() {
    if (!gamefix_status_button) return;
    gamefix_status_button->setIcon(StormIcons::Get(StormIcons::IconId::BoltLightning, 15));
    const auto* profile = Core::GameFixDatabase::GetProfileByTitleOrPath(
        m_current_addons_title_id, m_current_addons_game_path);
    const bool fixes_active = Core::GameFixDatabase::AreFixesEnabled() && profile != nullptr;
    if (fixes_active) {
        gamefix_status_button->setText(StormLangStorm11(
            QStringLiteral("Авто-фикс: Активен"), QStringLiteral("Auto-Fix: On"), QStringLiteral("Auto-Fix: Aktiv"), QStringLiteral("Auto-Fix : Actif"),
            QStringLiteral("自动修复: 开启"), QStringLiteral("자동 수정: 켜짐"), QStringLiteral("自動修正: オン"), QStringLiteral("Auto-Fix: Activado"),
            QStringLiteral("Auto-Fix: Attivo"), QStringLiteral("Auto-Fix: Ativo"), QStringLiteral("ऑटो-फिक्स: चालू")));
        StormDesign::ApplyDynamicProperty(gamefix_status_button, "stormStatusState",
                                          QStringLiteral("active"));
        gamefix_status_button->setToolTip(StormLang(
            QStringLiteral("[!] Активен профиль авто-исправления: %1\nНажмите для меню быстрых настроек (LSFG, DRS 100%, Reactive Flushing)"),
            QStringLiteral("[!] Active Auto-Fix profile: %1\nClick for Quick Settings menu (LSFG, DRS 100%, Reactive Flushing)"),
            QStringLiteral("[!] Aktives Auto-Fix-Profil: %1\nKlicken für Schnelleinstellungen"),
            QStringLiteral("[!] Profil Auto-Fix actif : %1\nCliquer pour les paramètres rapides"),
            QStringLiteral("[!] 已激活自动修复配置: %1\n点击打开快捷设置菜单"),
            QStringLiteral("[!] 自動修正プロファイル有効: %1\nクリックしてクイック設定メニューを表示")
        ).arg(QString::fromStdString(profile->game_name)));
    } else if (profile != nullptr) {
        gamefix_status_button->setText(StormLangStorm11(
            QStringLiteral("Авто-фикс: Готов"), QStringLiteral("Auto-Fix: Ready"), QStringLiteral("Auto-Fix: Bereit"), QStringLiteral("Auto-Fix : Prêt"),
            QStringLiteral("自动修复: 就绪"), QStringLiteral("자동 수정: 준비"), QStringLiteral("自動修正: 利用可能"), QStringLiteral("Auto-Fix: Listo"),
            QStringLiteral("Auto-Fix: Pronto"), QStringLiteral("Auto-Fix: Pronto"), QStringLiteral("ऑटो-फिक्स: तैयार")));
        StormDesign::ApplyDynamicProperty(gamefix_status_button, "stormStatusState", QString{});
        gamefix_status_button->setToolTip(StormLang(
            QStringLiteral("Доступен профиль авто-исправления: %1\nНажмите для применения или вызова быстрых настроек"),
            QStringLiteral("Auto-Fix profile available: %1\nClick to apply or open Quick Settings"),
            QStringLiteral("[!] Auto-Fix-Profil verfügbar: %1\nKlicken zum Anwenden oder für Schnelleinstellungen"),
            QStringLiteral("[!] Profil Auto-Fix disponible : %1\nCliquer pour appliquer ou ouvrir les paramètres rapides"),
            QStringLiteral("[!] 自动修复配置可用: %1\n点击应用或打开快捷设置"),
            QStringLiteral("[!] 自動修正プロファイル利用可能: %1\nクリックして適用またはクイック設定を開く")
        ).arg(QString::fromStdString(profile->game_name)));
    } else {
        const bool fg_on = Settings::values.frame_gen.GetValue();
        gamefix_status_button->setText(fg_on
            ? StormLangStorm11(QStringLiteral("LSFG: Включён"), QStringLiteral("LSFG: On"), QStringLiteral("LSFG: Ein"), QStringLiteral("LSFG : Activé"),
                               QStringLiteral("LSFG: 开启"), QStringLiteral("LSFG: 켜짐"), QStringLiteral("LSFG: オン"), QStringLiteral("LSFG: Activado"),
                               QStringLiteral("LSFG: Attivo"), QStringLiteral("LSFG: Ativo"), QStringLiteral("LSFG: चालू"))
            : StormLangStorm11(QStringLiteral("Быстро"), QStringLiteral("Quick"), QStringLiteral("Schnell"), QStringLiteral("Rapide"),
                               QStringLiteral("快捷"), QStringLiteral("빠른 설정"), QStringLiteral("クイック"), QStringLiteral("Rápido"),
                               QStringLiteral("Rapido"), QStringLiteral("Rápido"), QStringLiteral("त्वरित")));
        StormDesign::ApplyDynamicProperty(gamefix_status_button, "stormStatusState", QString{});
        gamefix_status_button->setToolTip(StormLang(
            QStringLiteral("Меню быстрых настроек (LSFG FrameGen, DRS 100%, Reactive Flushing, GPU Readback, HDR Bloom)"),
            QStringLiteral("Quick Settings menu (LSFG FrameGen, DRS 100%, Reactive Flushing, GPU Readback, HDR Bloom)"),
            QStringLiteral("Schnelleinstellungsmenü (LSFG FrameGen, DRS 100%, Reactive Flushing, GPU Readback, HDR Bloom)"),
            QStringLiteral("Menu des paramètres rapides (LSFG FrameGen, DRS 100%, Reactive Flushing, GPU Readback, HDR Bloom)"),
            QStringLiteral("快捷设置菜单 (LSFG 帧生成, DRS 100%, 响应式刷新, GPU 回读, HDR 泛光)"),
            QStringLiteral("クイック設定メニュー (LSFG フレーム生成, DRS 100%, リアクティブフラッシング, GPU リードバック, HDR ブルーム)")
        ));
    }
    ScheduleStatusBarResponsiveUpdate();
}

void MainWindow::UpdateAirplaneModeButton() {
    if (!airplane_mode_button) return;
    const bool airplane = Settings::values.airplane_mode.GetValue();
    airplane_mode_button->setIcon(StormIcons::Get(
        airplane ? StormIcons::IconId::NetworkOffline : StormIcons::IconId::NetworkOnline, 15));
    airplane_mode_button->setText(airplane
        ? StormLangStorm11(QStringLiteral("Режим полёта: Включён"), QStringLiteral("Airplane: On"), QStringLiteral("Flugmodus: Ein"), QStringLiteral("Mode avion : Activé"),
                           QStringLiteral("飞行模式: 开启"), QStringLiteral("비행기 모드: 켜짐"), QStringLiteral("機内モード: オン"), QStringLiteral("Modo avión: Activado"),
                           QStringLiteral("Modalità aereo: Attiva"), QStringLiteral("Modo avião: Ativado"), QStringLiteral("एयरप्लेन: चालू"))
        : StormLangStorm11(QStringLiteral("Режим полёта: Выключен"), QStringLiteral("Airplane: Off"), QStringLiteral("Flugmodus: Aus"), QStringLiteral("Mode avion : Désactivé"),
                           QStringLiteral("飞行模式: 关闭"), QStringLiteral("비행기 모드: 꺼짐"), QStringLiteral("機内モード: オフ"), QStringLiteral("Modo avión: Desactivado"),
                           QStringLiteral("Modalità aereo: Disattiva"), QStringLiteral("Modo avião: Desativado"), QStringLiteral("एयरप्लेन: बंद")));
    airplane_mode_button->setToolTip(StormLang(
        QStringLiteral("Режим полёта (отключение сетевых функций Switch)"),
        QStringLiteral("Airplane mode (disable Switch network functions)"),
        QStringLiteral("Flugmodus (Switch-Netzwerkfunktionen deaktivieren)"),
        QStringLiteral("Mode avion (désactive les fonctions réseau de la Switch)"),
        QStringLiteral("飞行模式 (禁用 Switch 网络功能)"),
        QStringLiteral("機内モード (Switch ネットワーク機能を無効化)")
    ));
    ScheduleStatusBarResponsiveUpdate();
}

void MainWindow::UpdateVSyncText() {
    if (!vsync_mode_button) return;
    const auto mode_short_label = [](Settings::VSyncMode mode) -> QString {
        switch (mode) {
        case Settings::VSyncMode::Immediate:
            return StormLangStorm11(QStringLiteral("Выключен"), QStringLiteral("Off"), QStringLiteral("Aus"), QStringLiteral("Désactivé"),
                                    QStringLiteral("关闭"), QStringLiteral("끄기"), QStringLiteral("オフ"), QStringLiteral("Desactivado"),
                                    QStringLiteral("Disattivato"), QStringLiteral("Desativado"), QStringLiteral("बंद"));
        case Settings::VSyncMode::Mailbox:     return QStringLiteral("Mailbox");
        case Settings::VSyncMode::Fifo:        return QStringLiteral("FIFO");
        case Settings::VSyncMode::FifoRelaxed: return QStringLiteral("FIFO Relaxed");
        default:                               return QStringLiteral("FIFO");
        }
    };
    const auto requested_vsync = Settings::values.vsync_mode.GetValue();
    const s32 active_raw = Settings::values.active_present_mode.load(std::memory_order_relaxed);
    const bool has_active =
        active_raw >= 0 && active_raw <= static_cast<s32>(Settings::VSyncMode::FifoRelaxed);
    const auto displayed_vsync =
        has_active ? static_cast<Settings::VSyncMode>(active_raw) : requested_vsync;
    const QString val_text = mode_short_label(displayed_vsync);
    vsync_mode_button->setIcon(StormIcons::Get(StormIcons::IconId::Frametime, 15));
    vsync_mode_button->setText(StormLangStorm11(
        QStringLiteral("VSync: %1"), QStringLiteral("VSync: %1"), QStringLiteral("VSync: %1"), QStringLiteral("VSync : %1"),
        QStringLiteral("垂直同步: %1"), QStringLiteral("수직 동기화: %1"), QStringLiteral("垂直同期: %1"), QStringLiteral("VSync: %1"),
        QStringLiteral("VSync: %1"), QStringLiteral("VSync: %1"), QStringLiteral("VSync: %1")).arg(val_text));
    if (has_active && displayed_vsync != requested_vsync) {
        vsync_mode_button->setToolTip(StormLang(
            QStringLiteral("Режим VSync: фактический %1 (запрошен %2 - недоступен на драйвере или ограничен)"),
            QStringLiteral("VSync mode: active %1 (requested %2 - unavailable on driver or overridden)"),
            QStringLiteral("VSync-Modus: aktiv %1 (angefordert %2 - vom Treiber nicht unterstützt oder überschrieben)"),
            QStringLiteral("Mode VSync : actif %1 (demandé %2 - non pris en charge par le pilote ou remplacé)"),
            QStringLiteral("垂直同步模式：实际 %1（已请求 %2 - 驱动不支持或已被覆盖）"),
            QStringLiteral("VSync モード: 実際 %1 (要求 %2 - ドライバ非対応または上書き)")
        ).arg(val_text, mode_short_label(requested_vsync)));
    } else if (has_active) {
        vsync_mode_button->setToolTip(StormLang(
            QStringLiteral("Фактический режим VSync: %1"),
            QStringLiteral("Active VSync mode: %1"),
            QStringLiteral("Aktiver VSync-Modus: %1"),
            QStringLiteral("Mode VSync actif : %1"),
            QStringLiteral("当前垂直同步模式：%1"),
            QStringLiteral("現在の VSync モード: %1")
        ).arg(val_text));
    } else {
        vsync_mode_button->setToolTip(StormLang(
            QStringLiteral("Режим VSync: %1"),
            QStringLiteral("VSync mode: %1"),
            QStringLiteral("VSync-Modus: %1"),
            QStringLiteral("Mode VSync : %1"),
            QStringLiteral("垂直同步模式：%1"),
            QStringLiteral("VSync モード: %1")
        ).arg(val_text));
    }
    ScheduleStatusBarResponsiveUpdate();
}

void MainWindow::UpdateSpeedLimitText() {
    if (!speed_limit_button) return;
    speed_limit_button->setIcon(StormIcons::Get(StormIcons::IconId::SpeedLimit, 15));
    if (!Settings::values.use_speed_limit.GetValue()) {
        speed_limit_button->setText(StormLangStorm11(
            QStringLiteral("Без лимита"), QStringLiteral("Unlimited"), QStringLiteral("Unbegrenzt"), QStringLiteral("Illimitée"),
            QStringLiteral("无限制"), QStringLiteral("제한 없음"), QStringLiteral("無制限"), QStringLiteral("Sin límite"),
            QStringLiteral("Illimitata"), QStringLiteral("Ilimitada"), QStringLiteral("असीमित")));
    } else {
        speed_limit_button->setText(QStringLiteral("%1%").arg(Settings::SpeedLimit()));
    }
    ScheduleStatusBarResponsiveUpdate();
}

void MainWindow::UpdateNvdecText() {
    if (!nvdec_status_button) return;
    QString val_text = StormLang(QStringLiteral("ГПУ"), QStringLiteral("GPU"));
    switch (Settings::values.nvdec_emulation.GetValue()) {
    case Settings::NvdecEmulation::Off:
        val_text = StormLangStorm11(QStringLiteral("Выключено"), QStringLiteral("Off"), QStringLiteral("Aus"), QStringLiteral("Désactivé"),
                                    QStringLiteral("关闭"), QStringLiteral("끄기"), QStringLiteral("オフ"), QStringLiteral("Desactivado"),
                                    QStringLiteral("Disattivato"), QStringLiteral("Desativado"), QStringLiteral("बंद"));
        break;
    case Settings::NvdecEmulation::Cpu:
        val_text = StormLang(QStringLiteral("ЦП"), QStringLiteral("CPU"));
        break;
    case Settings::NvdecEmulation::Gpu:
        break;
    case Settings::NvdecEmulation::Hybrid:
        val_text = StormLangStorm11(QStringLiteral("Гибрид"), QStringLiteral("Hybrid"), QStringLiteral("Hybrid"), QStringLiteral("Hybride"),
                                    QStringLiteral("混合"), QStringLiteral("하이브리드"), QStringLiteral("ハイブリッド"), QStringLiteral("Híbrido"),
                                    QStringLiteral("Ibrido"), QStringLiteral("Híbrido"), QStringLiteral("हाइब्रिड"));
        break;
    default:
        break;
    }
    nvdec_status_button->setIcon(StormIcons::Get(StormIcons::IconId::Camera, 15));
    nvdec_status_button->setText(QStringLiteral("NVDEC: %1").arg(val_text));
    ScheduleStatusBarResponsiveUpdate();
}

void MainWindow::UpdateCpuAccuracyText() {
    if (!cpu_accuracy_button) return;
    QString val_text = StormLangStorm11(QStringLiteral("Авто"), QStringLiteral("Auto"), QStringLiteral("Auto"), QStringLiteral("Auto"),
                                        QStringLiteral("自动"), QStringLiteral("자동"), QStringLiteral("自動"), QStringLiteral("Auto"),
                                        QStringLiteral("Auto"), QStringLiteral("Auto"), QStringLiteral("ऑटो"));
    switch (Settings::values.cpu_accuracy.GetValue()) {
    case Settings::CpuAccuracy::Accurate:
        val_text = StormLangStorm11(QStringLiteral("Точно"), QStringLiteral("Accurate"), QStringLiteral("Genau"), QStringLiteral("Précis"),
                                    QStringLiteral("准确"), QStringLiteral("정확함"), QStringLiteral("正確"), QStringLiteral("Preciso"),
                                    QStringLiteral("Accurato"), QStringLiteral("Preciso"), QStringLiteral("सटीक"));
        break;
    case Settings::CpuAccuracy::Unsafe:
        val_text = StormLangStorm11(QStringLiteral("Небезопасно"), QStringLiteral("Unsafe"), QStringLiteral("Unsicher"), QStringLiteral("Non sécurisé"),
                                    QStringLiteral("不安全"), QStringLiteral("안전하지 않음"), QStringLiteral("非安全"), QStringLiteral("Inseguro"),
                                    QStringLiteral("Non sicuro"), QStringLiteral("Inseguro"), QStringLiteral("असुरक्षित"));
        break;
    case Settings::CpuAccuracy::Paranoid:
        val_text = StormLangStorm11(QStringLiteral("Параноид"), QStringLiteral("Paranoid"), QStringLiteral("Paranoid"), QStringLiteral("Paranoïaque"),
                                    QStringLiteral("偏执"), QStringLiteral("편집증"), QStringLiteral("パラノイド"), QStringLiteral("Paranoico"),
                                    QStringLiteral("Paranoico"), QStringLiteral("Paranoico"), QStringLiteral("पैरानॉइड"));
        break;
    case Settings::CpuAccuracy::Debugging:
        val_text = StormLangStorm11(QStringLiteral("Отладка"), QStringLiteral("Debugging"), QStringLiteral("Debugging"), QStringLiteral("Débogage"),
                                    QStringLiteral("调试"), QStringLiteral("디버깅"), QStringLiteral("デバッグ"), QStringLiteral("Depuración"),
                                    QStringLiteral("Debug"), QStringLiteral("Depuração"), QStringLiteral("डीबगिंग"));
        break;
    case Settings::CpuAccuracy::Auto:
    default:
        break;
    }
    cpu_accuracy_button->setIcon(StormIcons::Get(StormIcons::IconId::CatCpu, 15));
    cpu_accuracy_button->setText(StormLangStorm11(
        QStringLiteral("Точность ЦП: %1"), QStringLiteral("CPU accuracy: %1"), QStringLiteral("CPU-Genauigkeit: %1"), QStringLiteral("Précision CPU : %1"),
        QStringLiteral("CPU 精度: %1"), QStringLiteral("CPU 정확도: %1"), QStringLiteral("CPU 精度: %1"), QStringLiteral("Precisión CPU: %1"),
        QStringLiteral("Precisione CPU: %1"), QStringLiteral("Precisão CPU: %1"), QStringLiteral("CPU सटीकता: %1")).arg(val_text));
    ScheduleStatusBarResponsiveUpdate();
}

void MainWindow::UpdateDiskCacheText() {
    if (!disk_cache_button) return;
    const bool enabled = Settings::values.use_disk_shader_cache.GetValue();
    disk_cache_button->setIcon(StormIcons::Get(StormIcons::IconId::SaveDisk, 15));
    disk_cache_button->setText(enabled
        ? StormLangStorm11(QStringLiteral("Кэш шейдеров: Включён"), QStringLiteral("Disk cache: On"), QStringLiteral("Shader-Cache: Ein"), QStringLiteral("Cache disque : Activé"),
                           QStringLiteral("着色器缓存: 开启"), QStringLiteral("디스크 캐시: 켜짐"), QStringLiteral("シェーダーキャッシュ: オン"), QStringLiteral("Caché de disco: Activada"),
                           QStringLiteral("Cache disco: Attiva"), QStringLiteral("Cache de disco: Ativo"), QStringLiteral("डिस्क कैश: चालू"))
        : StormLangStorm11(QStringLiteral("Кэш шейдеров: Выключен"), QStringLiteral("Disk cache: Off"), QStringLiteral("Shader-Cache: Aus"), QStringLiteral("Cache disque : Désactivé"),
                           QStringLiteral("着色器缓存: 关闭"), QStringLiteral("디스크 캐시: 꺼짐"), QStringLiteral("シェーダーキャッシュ: オフ"), QStringLiteral("Caché de disco: Desactivada"),
                           QStringLiteral("Cache disco: Disattiva"), QStringLiteral("Cache de disco: Desativado"), QStringLiteral("डिस्क कैश: बंद")));
    ScheduleStatusBarResponsiveUpdate();
}

void MainWindow::UpdateRefreshButton() {
    if (!refresh_button) return;
    refresh_button->setIcon(StormIcons::Get(StormIcons::IconId::Refresh, 15));
    refresh_button->setText(StormLangStorm11(
        QStringLiteral("Обновить"), QStringLiteral("Refresh"), QStringLiteral("Aktualisieren"), QStringLiteral("Actualiser"),
        QStringLiteral("刷新"), QStringLiteral("새로고침"), QStringLiteral("更新"), QStringLiteral("Actualizar"),
        QStringLiteral("Aggiorna"), QStringLiteral("Atualizar"), QStringLiteral("रीफ़्रेश करें")));
    refresh_button->setToolTip(StormLang(
        QStringLiteral("Обновить список игр"),
        QStringLiteral("Refresh game list"),
        QStringLiteral("Spielliste aktualisieren"),
        QStringLiteral("Actualiser la liste des jeux"),
        QStringLiteral("刷新游戏列表"),
        QStringLiteral("ゲームリストを更新")
    ));
    ScheduleStatusBarResponsiveUpdate();
}

void MainWindow::UpdateFullscreenButton() {
    if (!fullscreen_button) return;
    const bool is_full = ui->action_Fullscreen->isChecked();
    fullscreen_button->setIcon(StormIcons::Get(StormIcons::IconId::TabUi, 15));
    fullscreen_button->setText(is_full
        ? StormLangStorm11(QStringLiteral("Экран: Полный"), QStringLiteral("Screen: Fullscreen"), QStringLiteral("Bildschirm: Vollbild"), QStringLiteral("Écran : Plein écran"),
                           QStringLiteral("屏幕: 全屏"), QStringLiteral("화면: 전체 화면"), QStringLiteral("画面: フルスクリーン"), QStringLiteral("Pantalla: Completa"),
                           QStringLiteral("Schermo: Intero"), QStringLiteral("Tela: Cheia"), QStringLiteral("स्क्रीन: पूर्ण"))
        : StormLangStorm11(QStringLiteral("Экран: Окно"), QStringLiteral("Screen: Windowed"), QStringLiteral("Bildschirm: Fenster"), QStringLiteral("Écran : Fenêtre"),
                           QStringLiteral("屏幕: 窗口"), QStringLiteral("화면: 창 모드"), QStringLiteral("画面: ウィンドウ"), QStringLiteral("Pantalla: Ventana"),
                           QStringLiteral("Schermo: Finestra"), QStringLiteral("Tela: Janela"), QStringLiteral("स्क्रीन: विंडो")));
    ScheduleStatusBarResponsiveUpdate();
}

void MainWindow::UpdateMuteButton() {
    if (!mute_button) return;
    const bool muted = Settings::values.audio_muted.GetValue();
    mute_button->setIcon(StormIcons::Get(muted ? StormIcons::IconId::VolumeMute : StormIcons::IconId::VolumeHigh, 15));
    mute_button->setText(muted
        ? StormLangStorm11(QStringLiteral("Звук: Выключен"), QStringLiteral("Sound: Muted"), QStringLiteral("Ton: Stumm"), QStringLiteral("Son : Muet"),
                           QStringLiteral("声音: 静音"), QStringLiteral("소리: 음소거"), QStringLiteral("サウンド: 消音"), QStringLiteral("Sonido: Silenciado"),
                           QStringLiteral("Audio: Muto"), QStringLiteral("Som: Mudo"), QStringLiteral("ध्वनि: म्यूट"))
        : StormLangStorm11(QStringLiteral("Звук: Включён"), QStringLiteral("Sound: On"), QStringLiteral("Ton: Ein"), QStringLiteral("Son : Activé"),
                           QStringLiteral("声音: 开启"), QStringLiteral("소리: 켜짐"), QStringLiteral("サウンド: オン"), QStringLiteral("Sonido: Activado"),
                           QStringLiteral("Audio: Attivo"), QStringLiteral("Som: Ativo"), QStringLiteral("ध्वनि: चालू")));
    ScheduleStatusBarResponsiveUpdate();
}

