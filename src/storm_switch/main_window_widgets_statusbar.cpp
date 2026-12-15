// SPDX-FileCopyrightText: Copyright 2026 STORM TEAM
// SPDX-License-Identifier: GPL-3.0-or-later

// Z-17: MainWindow status bar quick-toggle buttons and volume popup.
// Split out of main_window_widgets.cpp.

#include "storm_switch/main_window_internal.h"
#include "storm_switch/common/storm_icons.h"
#include <QScreen>

namespace {

QPushButton* CreateStatusBarButton(const QString& object_name, bool checkable = false) {
    auto* button = new QPushButton();
    button->setObjectName(object_name);
    button->setFocusPolicy(Qt::NoFocus);
    if (checkable) {
        button->setCheckable(true);
    }
    return button;
}

template <typename Fn>
void BindStatusBarDualClick(QPushButton* button, Fn&& handler) {
    QObject::connect(button, &QPushButton::clicked, handler);
    button->setContextMenuPolicy(Qt::CustomContextMenu);
    QObject::connect(button, &QPushButton::customContextMenuRequested, handler);
}

QString RestartRequiredLockHeader() {
    return StormLang(QStringLiteral("Недоступно во время игры (требуется перезапуск)"),
                     QStringLiteral("Unavailable while running (restart required)"));
}

template <typename EnumT, typename SelectFn, typename ShowMenuFn>
void ShowEnumSettingMenu(QWidget* parent, QPushButton* button, EnumT current_value,
                         bool lock_while_running, const QString& lock_header,
                         bool repaint_button, SelectFn&& on_select, ShowMenuFn&& show_menu_at) {
    QMenu context_menu(parent);
    if (lock_while_running) {
        auto* lock_hdr = context_menu.addAction(lock_header);
        lock_hdr->setEnabled(false);
        context_menu.addSeparator();
    }
    const auto options = GetSettingsEnumOptions<EnumT>(parent);
    for (const auto& opt : options) {
        const EnumT val = opt.first;
        auto* act = context_menu.addAction(opt.second, [val, &on_select]() { on_select(val); });
        act->setCheckable(true);
        act->setChecked(val == current_value);
        if (lock_while_running) {
            act->setEnabled(false);
        }
    }
    show_menu_at(context_menu, button);
    if (repaint_button) {
        button->repaint();
    }
}

QAction* AddToggleQuickFixAction(QMenu& menu, const QString& label, StormIcons::IconId icon_id,
                                 bool checked, const std::function<void()>& on_trigger) {
    auto* act = menu.addAction(label, on_trigger);
    act->setIcon(StormIcons::Get(icon_id, 16));
    act->setCheckable(true);
    act->setChecked(checked);
    return act;
}

void CopyAddonsListToClipboard(u64 title_id, const QString& game_name, QStatusBar* status_bar) {
    const FileSys::PatchManager pm(title_id, QtCommon::system->GetFileSystemController(),
                                   QtCommon::system->GetContentProvider());
    const auto pts = pm.GetPatches();
    QStringList lines;
    lines << QStringLiteral("STORM SWITCH - ") +
                 StormLang(QStringLiteral("Список дополнений"), QStringLiteral("Add-ons List"),
                           QStringLiteral("Add-ons-Liste"), QStringLiteral("Liste des extensions"),
                           QStringLiteral("附加组件列表"), QStringLiteral("アドオンリスト"));
    lines << QStringLiteral("%1: %2 (ID: 0x%3)")
                 .arg(StormLang(QStringLiteral("Игра"), QStringLiteral("Game"),
                                QStringLiteral("Spiel"), QStringLiteral("Jeu"),
                                QStringLiteral("游戏"), QStringLiteral("ゲーム")),
                      game_name,
                      QStringLiteral("%1").arg(title_id, 16, 16, QLatin1Char('0')).toUpper());
    lines << QStringLiteral("------------------------------------------------------------");
    int idx = 1;
    for (const auto& p : pts) {
        if (p.type != FileSys::PatchType::DLC && p.type != FileSys::PatchType::Mod &&
            p.type != FileSys::PatchType::Update) {
            continue;
        }
        const QString ptype =
            (p.type == FileSys::PatchType::Update)
                ? StormLang(QStringLiteral("Обновление"), QStringLiteral("Update"),
                            QStringLiteral("Update"), QStringLiteral("Mise à jour"),
                            QStringLiteral("更新"), QStringLiteral("更新"))
            : (p.type == FileSys::PatchType::DLC) ? QStringLiteral("DLC")
                                                  : QStringLiteral("Mod");
        const QString status_str =
            p.enabled ? StormLang(QStringLiteral("Включено"), QStringLiteral("Enabled"),
                                  QStringLiteral("Aktiviert"), QStringLiteral("Activé"),
                                  QStringLiteral("已启用"), QStringLiteral("有効"))
                      : StormLang(QStringLiteral("Отключено"), QStringLiteral("Disabled"),
                                  QStringLiteral("Deaktiviert"), QStringLiteral("Désactivé"),
                                  QStringLiteral("已禁用"), QStringLiteral("無効"));
        lines << QStringLiteral("%1. 0x%2 - [%3] %4 (%5)")
                     .arg(QString::number(idx++),
                          QStringLiteral("%1").arg(p.title_id, 16, 16, QLatin1Char('0')).toUpper(),
                          ptype, QString::fromStdString(p.name), status_str);
    }
    QGuiApplication::clipboard()->setText(lines.join(QLatin1Char('\n')));
    status_bar->showMessage(
        StormLang(QStringLiteral("Список дополнений скопирован в буфер обмена."),
                  QStringLiteral("Add-ons list copied to clipboard."),
                  QStringLiteral("Add-ons-Liste in die Zwischenablage kopiert."),
                  QStringLiteral("Liste des extensions copiée dans le presse-papiers."),
                  QStringLiteral("附加组件列表已复制到剪贴板。"),
                  QStringLiteral("アドオンリストをクリップボードにコピーしました。")),
        3000);
}

} // namespace

void MainWindow::InitializeStatusBarControls() {
    InitializeStatusBarVolumeControl();
    InitializeStatusBarRenderButtons();
    InitializeStatusBarGraphicsButtons();
    InitializeStatusBarModeButtons();
}

void MainWindow::InitializeStatusBarVolumeControl() {
    volume_popup = new QWidget(this);
    volume_popup->setObjectName(QStringLiteral("StormVolumePopup"));
    volume_popup->setAttribute(Qt::WA_StyledBackground, true);
    volume_popup->setWindowFlags(Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint | Qt::Popup);
    auto* pop_layout = new QVBoxLayout(volume_popup);
    pop_layout->setContentsMargins(10, 8, 10, 8);
    pop_layout->setSpacing(6);
    volume_val_label = new QLabel(tr("Volume: 100%"), volume_popup);
    volume_val_label->setObjectName(QStringLiteral("StormVolumeValLabel"));
    UpdateVolumePopupStyle();
    volume_val_label->setAlignment(Qt::AlignCenter);
    pop_layout->addWidget(volume_val_label);

    volume_slider = new QSlider(Qt::Horizontal, volume_popup);
    volume_slider->setObjectName(QStringLiteral("volume_slider"));
    volume_slider->setMaximum(200);
    volume_slider->setPageStep(5);
    volume_slider->setTickPosition(QSlider::TicksBelow);
    volume_slider->setTickInterval(25);
    pop_layout->addWidget(volume_slider);

    auto* scale_layout = new QHBoxLayout();
    scale_layout->setContentsMargins(0, 0, 0, 0);
    const QStringList ticks = {QStringLiteral("0%"), QStringLiteral("50%"),
                               QStringLiteral("100%"), QStringLiteral("150%"),
                               QStringLiteral("200%")};
    for (const QString& tick : ticks) {
        auto* lbl = new QLabel(tick, volume_popup);
        lbl->setObjectName(QStringLiteral("StormVolumeTickLabel"));
        lbl->setAlignment(Qt::AlignCenter);
        scale_layout->addWidget(lbl);
    }
    pop_layout->addLayout(scale_layout);

    auto* preset_layout = new QHBoxLayout();
    preset_layout->setContentsMargins(0, 2, 0, 0);
    preset_layout->setSpacing(4);
    for (int p_val : {0, 50, 100, 150, 200}) {
        auto* btn = new QPushButton(QStringLiteral("%1%").arg(p_val), volume_popup);
        btn->setFocusPolicy(Qt::NoFocus);
        connect(btn, &QPushButton::clicked, this, [this, p_val] {
            Settings::values.audio_muted.SetValue(false);
            Settings::values.volume.SetValue(static_cast<u8>(p_val));
            UpdateVolumeUI();
            UpdateMuteButton();
            ApplyDynamicSettingChange();
        });
        preset_layout->addWidget(btn);
    }
    pop_layout->addLayout(preset_layout);

    volume_button = new VolumeButton();
    volume_button->setObjectName(QStringLiteral("TogglableStatusBarButton"));
    volume_button->setFocusPolicy(Qt::NoFocus);
    volume_button->setCheckable(true);
    UpdateVolumeUI();

    connect(volume_slider, &QSlider::valueChanged, this, [this](int percentage) {
        Settings::values.audio_muted.SetValue(false);
        Settings::values.volume.SetValue(static_cast<u8>(percentage));
        UpdateVolumeUI();
        UpdateMuteButton();
        ApplyDynamicSettingChange();
    });
    connect(volume_button, &QPushButton::clicked, this, [this] {
        UpdateVolumeUI();
        if (!volume_popup->isVisible()) {
            volume_popup->adjustSize();
            const QSize pop_sz = volume_popup->size();
            const QPoint anchor = volume_button->mapToGlobal(QPoint(0, 0));
            const QScreen* scr = QApplication::screenAt(anchor);
            if (!scr) {
                scr = QApplication::primaryScreen();
            }
            const QRect avail = scr ? scr->availableGeometry() : QRect(0, 0, 1920, 1080);
            const int popup_x =
                std::clamp(anchor.x() + (volume_button->width() - pop_sz.width()) / 2,
                           avail.left(), std::max(avail.left(), avail.right() - pop_sz.width() + 1));
            const int popup_y =
                std::clamp(anchor.y() - pop_sz.height() - 6, avail.top(),
                           std::max(avail.top(), avail.bottom() - pop_sz.height() + 1));
            volume_popup->move(popup_x, popup_y);
            volume_popup->show();
            volume_popup->raise();
        } else {
            volume_popup->hide();
        }
    });
    volume_button->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(volume_button, &QPushButton::customContextMenuRequested, [this](const QPoint&) {
        QMenu context_menu(this);
        const bool muted = Settings::values.audio_muted.GetValue();
        context_menu.addAction(
            muted ? StormLang(QStringLiteral("Включить звук"), QStringLiteral("Unmute"),
                              QStringLiteral("Ton einschalten"), QStringLiteral("Activer le son"),
                              QStringLiteral("取消静音"), QStringLiteral("ミュート解除"))
                  : StormLang(QStringLiteral("Отключить звук"), QStringLiteral("Mute"),
                              QStringLiteral("Stummschalten"), QStringLiteral("Couper le son"),
                              QStringLiteral("静音"), QStringLiteral("ミュート")),
            [this] {
                OnMute();
                ApplyDynamicSettingChange();
            });
        context_menu.addAction(
            StormLang(QStringLiteral("Сбросить громкость (100%)"),
                      QStringLiteral("Reset volume (100%)"),
                      QStringLiteral("Lautstärke zurücksetzen (100%)"),
                      QStringLiteral("Réinitialiser le volume (100 %)"),
                      QStringLiteral("重置音量 (100%)"),
                      QStringLiteral("音量をリセット (100%)")),
            [this] {
                Settings::values.volume.SetValue(100);
                UpdateVolumeUI();
                ApplyDynamicSettingChange();
            });
        ShowMenuAtWidget(context_menu, volume_button);
        volume_button->repaint();
    });
    connect(volume_button, &VolumeButton::VolumeChanged, this, &MainWindow::UpdateVolumeUI);
}

void MainWindow::InitializeStatusBarRenderButtons() {
    auto show_at = [this](QMenu& menu, QPushButton* btn) { ShowMenuAtWidget(menu, btn); };

    // Setup Renderer API button
    renderer_status_button = CreateStatusBarButton(QStringLiteral("RendererStatusBarButton"), true);
    UpdateAPIText();
    renderer_status_button->setChecked(Settings::values.renderer_backend.GetValue() ==
                                       Settings::RendererBackend::Vulkan);
    BindStatusBarDualClick(renderer_status_button, [this, show_at]() {
        ShowEnumSettingMenu<Settings::RendererBackend>(
            this, renderer_status_button, Settings::values.renderer_backend.GetValue(),
            emulation_running,
            StormLang(QStringLiteral("Недоступно во время игры (требуется остановка)"),
                      QStringLiteral("Unavailable while game is running (stop game first)")),
            true,
            [this](Settings::RendererBackend val) {
                ApplyStatusBarSwitchableSettingNoBackup(Settings::values.renderer_backend, val,
                                                        current_game_path, last_filename_booted);
                UpdateAPIText();
                ApplyDynamicSettingChange();
            },
            show_at);
    });

    // Setup GPU Accuracy button
    gpu_accuracy_button = CreateStatusBarButton(QStringLiteral("GPUStatusBarButton"), true);
    UpdateGPUAccuracyButton();
    BindStatusBarDualClick(gpu_accuracy_button, [this, show_at]() {
        ShowEnumSettingMenu<Settings::GpuAccuracy>(
            this, gpu_accuracy_button, Settings::values.gpu_accuracy.GetValue(), false, {}, true,
            [this](Settings::GpuAccuracy val) {
                ApplyStatusBarSwitchableSetting(Settings::values.gpu_accuracy, val,
                                                m_session_backup.is_active,
                                                m_session_backup.gpu_accuracy, current_game_path,
                                                last_filename_booted);
                UpdateGPUAccuracyButton();
                ApplyDynamicSettingChange();
            },
            show_at);
    });

    // Setup CPU Accuracy button
    cpu_accuracy_button = CreateStatusBarButton(QStringLiteral("TogglableStatusBarButton"));
    UpdateCpuAccuracyText();
    BindStatusBarDualClick(cpu_accuracy_button, [this, show_at]() {
        ShowEnumSettingMenu<Settings::CpuAccuracy>(
            this, cpu_accuracy_button, Settings::values.cpu_accuracy.GetValue(),
            emulation_running, RestartRequiredLockHeader(), false,
            [this](Settings::CpuAccuracy val) {
                ApplyStatusBarSwitchableSetting(Settings::values.cpu_accuracy, val,
                                                m_session_backup.is_active,
                                                m_session_backup.cpu_accuracy, current_game_path,
                                                last_filename_booted);
                UpdateCpuAccuracyText();
                ApplyDynamicSettingChange();
            },
            show_at);
    });

    // Setup VSync button
    vsync_mode_button = CreateStatusBarButton(QStringLiteral("TogglableStatusBarButton"));
    UpdateVSyncText();
    BindStatusBarDualClick(vsync_mode_button, [this]() {
        QMenu context_menu(this);
        const auto cur_vsync = Settings::values.vsync_mode.GetValue();
        const u32 supported_mask =
            Settings::values.supported_present_modes_mask.load(std::memory_order_relaxed);
        const s32 active_raw =
            Settings::values.active_present_mode.load(std::memory_order_relaxed);
        const bool has_active =
            active_raw >= 0 && active_raw <= static_cast<s32>(Settings::VSyncMode::FifoRelaxed);
        for (const auto& opt : GetSettingsVSyncOptions()) {
            const bool supported = supported_mask == 0 ||
                                   ((supported_mask & (1u << static_cast<u32>(opt.first))) != 0);
            QString label = opt.second;
            if (!supported) {
                label += StormLang(QStringLiteral(" (не поддерживается)"),
                                   QStringLiteral(" (unsupported)"),
                                   QStringLiteral(" (nicht unterstützt)"),
                                   QStringLiteral(" (non pris en charge)"),
                                   QStringLiteral(" (不支持)"), QStringLiteral(" (非対応)"));
            } else if (has_active && static_cast<Settings::VSyncMode>(active_raw) == opt.first &&
                       opt.first != cur_vsync) {
                label += StormLang(QStringLiteral(" (активно)"), QStringLiteral(" (active)"),
                                   QStringLiteral(" (aktiv)"), QStringLiteral(" (actif)"),
                                   QStringLiteral(" (当前生效)"), QStringLiteral(" (有効)"));
            }
            auto* act = context_menu.addAction(label, [this, opt] {
                ApplyStatusBarSwitchableSettingNoBackup(Settings::values.vsync_mode, opt.first,
                                                        current_game_path, last_filename_booted);
                UpdateVSyncText();
                ApplyDynamicSettingChange();
            });
            act->setCheckable(true);
            act->setChecked(opt.first == cur_vsync);
            act->setEnabled(supported);
        }
        ShowMenuAtWidget(context_menu, vsync_mode_button);
    });

    // Setup DMA Accuracy button
    dma_accuracy_button = CreateStatusBarButton(QStringLiteral("TogglableStatusBarButton"));
    UpdateDmaText();
    BindStatusBarDualClick(dma_accuracy_button, [this, show_at]() {
        ShowEnumSettingMenu<Settings::DmaAccuracy>(
            this, dma_accuracy_button, Settings::values.dma_accuracy.GetValue(), false, {}, false,
            [this](Settings::DmaAccuracy val) {
                ApplyStatusBarSwitchableSetting(Settings::values.dma_accuracy, val,
                                                m_session_backup.is_active,
                                                m_session_backup.dma_accuracy, current_game_path,
                                                last_filename_booted);
                UpdateDmaText();
                ApplyDynamicSettingChange();
            },
            show_at);
    });

    // Setup GPU Fence button
    gpu_fence_button = CreateStatusBarButton(QStringLiteral("TogglableStatusBarButton"));
    UpdateGpuFenceText();
    BindStatusBarDualClick(gpu_fence_button, [this, show_at]() {
        ShowEnumSettingMenu<Settings::GpuFenceBehavior>(
            this, gpu_fence_button, Settings::values.gpu_fence_behavior.GetValue(), false, {},
            false,
            [this](Settings::GpuFenceBehavior val) {
                ApplyStatusBarSwitchableSetting(
                    Settings::values.gpu_fence_behavior, val, m_session_backup.is_active,
                    m_session_backup.gpu_fence_behavior, current_game_path, last_filename_booted);
                UpdateGpuFenceText();
                ApplyDynamicSettingChange();
            },
            show_at);
    });

    // Setup NVDEC button
    nvdec_status_button = CreateStatusBarButton(QStringLiteral("TogglableStatusBarButton"));
    UpdateNvdecText();
    BindStatusBarDualClick(nvdec_status_button, [this, show_at]() {
        ShowEnumSettingMenu<Settings::NvdecEmulation>(
            this, nvdec_status_button, Settings::values.nvdec_emulation.GetValue(),
            emulation_running, RestartRequiredLockHeader(), false,
            [this](Settings::NvdecEmulation val) {
                ApplyStatusBarSwitchableSetting(
                    Settings::values.nvdec_emulation, val, m_session_backup.is_active,
                    m_session_backup.nvdec_emulation, current_game_path, last_filename_booted);
                UpdateNvdecText();
                ApplyDynamicSettingChange();
            },
            show_at);
    });
}

void MainWindow::InitializeStatusBarGraphicsButtons() {
    auto show_at = [this](QMenu& menu, QPushButton* btn) { ShowMenuAtWidget(menu, btn); };

    // Setup AA button
    aa_status_button = CreateStatusBarButton(QStringLiteral("TogglableStatusBarButton"), true);
    UpdateAAText();
    BindStatusBarDualClick(aa_status_button, [this, show_at]() {
        ShowEnumSettingMenu<Settings::AntiAliasing>(
            this, aa_status_button, Settings::values.anti_aliasing.GetValue(), false, {}, true,
            [this](Settings::AntiAliasing val) {
                ApplyStatusBarSwitchableSetting(Settings::values.anti_aliasing, val,
                                                m_session_backup.is_active,
                                                m_session_backup.anti_aliasing, current_game_path,
                                                last_filename_booted);
                UpdateAAText();
                ApplyDynamicSettingChange();
            },
            show_at);
    });

    // Setup Filter button
    filter_status_button = CreateStatusBarButton(QStringLiteral("TogglableStatusBarButton"), true);
    UpdateFilterText();
    BindStatusBarDualClick(filter_status_button, [this]() {
        QMenu context_menu(this);
        const auto cur_filter = Settings::values.scaling_filter.GetValue();
        for (const auto& opt : GetSettingsEnumOptions<Settings::ScalingFilter>(this)) {
            auto* act = context_menu.addAction(opt.second, [this, opt] {
                ApplyStatusBarSwitchableSetting(Settings::values.scaling_filter, opt.first,
                                                m_session_backup.is_active,
                                                m_session_backup.scaling_filter, current_game_path,
                                                last_filename_booted);
                UpdateFilterText();
                ApplyDynamicSettingChange();
            });
            act->setCheckable(true);
            act->setChecked(opt.first == cur_filter);
        }
        if (cur_filter == Settings::ScalingFilter::Fsr ||
            cur_filter == Settings::ScalingFilter::Fsr3 ||
            cur_filter == Settings::ScalingFilter::Fsr31) {
            context_menu.addSeparator();
            auto* mode_header = context_menu.addAction(StormLang11(
                QStringLiteral("Режим качества FSR 2.0 / 3:"),
                QStringLiteral("FSR 2.0 / 3 Quality Mode:"),
                QStringLiteral("FSR 2.0 / 3 Qualitätsmodus:"),
                QStringLiteral("Mode de qualité FSR 2.0 / 3 :"),
                QStringLiteral("Modo de calidad FSR 2.0 / 3:"),
                QStringLiteral("Modalità qualità FSR 2.0 / 3:"),
                QStringLiteral("Modo de qualidade FSR 2.0 / 3:"),
                QStringLiteral("FSR 2.0 / 3 质量模式:"),
                QStringLiteral("FSR 2.0 / 3 品質モード:"),
                QStringLiteral("FSR 2.0 / 3 품질 모드:"),
                QStringLiteral("وضع جودة FSR 2.0 / 3:"),
                QStringLiteral("FSR 2.0 / 3 गुणवत्ता मोड:")));
            mode_header->setEnabled(false);

            const auto cur_mode = Settings::values.fsr2_quality_mode.GetValue();
            for (const auto& q_opt : GetSettingsEnumOptions<Settings::Fsr2QualityMode>(this)) {
                auto* q_act = context_menu.addAction(
                    QStringLiteral("   ") + q_opt.second, [this, q_opt] {
                        ApplyStatusBarSwitchableSetting(
                            Settings::values.fsr2_quality_mode, q_opt.first,
                            m_session_backup.is_active, m_session_backup.fsr2_quality_mode,
                            current_game_path, last_filename_booted);
                        ApplyDynamicSettingChange();
                    });
                q_act->setCheckable(true);
                q_act->setChecked(q_opt.first == cur_mode);
            }
        }
        ShowMenuAtWidget(context_menu, filter_status_button);
        filter_status_button->repaint();
    });

    // Setup Post-Processing Shader button (RetroArch 75-preset catalog)
    StormShaders::SyncShaderFromQSettings();
    shader_status_button = CreateStatusBarButton(QStringLiteral("TogglableStatusBarButton"), true);
    UpdateShaderText();
    BindStatusBarDualClick(shader_status_button, [this]() {
        const int cur_shader = Settings::values.post_processing_shader.GetValue();
        StormShaders::ShowSearchableShaderPopup(
            shader_status_button, cur_shader, [this](int chosen_idx) {
                StormShaders::ApplyShaderByIndex(chosen_idx);
                ApplyStatusBarSwitchableSettingNoBackup(Settings::values.post_processing_shader,
                                                        chosen_idx, current_game_path,
                                                        last_filename_booted);
                UpdateShaderText();
                UpdateFilterText();
                ApplyDynamicSettingChange();
                const auto& cat = StormShaders::GetRetroArchShaderCatalog();
                if (chosen_idx >= 0 && chosen_idx < static_cast<int>(cat.size())) {
                    const QString sname =
                        StormShaders::GetLocalizedName(cat[static_cast<std::size_t>(chosen_idx)]);
                    const QString sh_title = StormLang11(
                        QStringLiteral("Шейдер постобработки"),
                        QStringLiteral("Post-processing shader"),
                        QStringLiteral("Post-Processing-Shader"),
                        QStringLiteral("Shader de post-traitement"),
                        QStringLiteral("Sombreador de postprocesado"),
                        QStringLiteral("Shader post-elaborazione"),
                        QStringLiteral("Shader de pós-processamento"),
                        QStringLiteral("后处理着色器"),
                        QStringLiteral("ポストプロセスシェーダー"),
                        QStringLiteral("후처리 셰이더"),
                        QStringLiteral("مظلل المعالجة اللاحقة"));
                    const QString sh_msg = StormLang11(
                        QStringLiteral("Активный профиль шейдера: %1"),
                        QStringLiteral("Active shader profile: %1"),
                        QStringLiteral("Aktives Shader-Profil: %1"),
                        QStringLiteral("Profil de shader actif : %1"),
                        QStringLiteral("Perfil de sombreador activo: %1"),
                        QStringLiteral("Profilo shader attivo: %1"),
                        QStringLiteral("Perfil de shader ativo: %1"),
                        QStringLiteral("当前启用着色器配置：%1"),
                        QStringLiteral("有効なシェーダープロファイル: %1"),
                        QStringLiteral("활성 셰이더 프로필: %1"),
                        QStringLiteral("ملف المظلل النشط: %1")).arg(sname);
                    statusBar()->showMessage(sh_title + QStringLiteral(" - ") + sh_msg, 4000);
                    if (in_game_notification) {
                        in_game_notification->ShowNotification(
                            sh_title, sh_msg, QColor(168, 85, 247), QString{}, 2800);
                    }
                }
            });
        shader_status_button->repaint();
    });

    // Setup Aspect Ratio button
    aspect_ratio_button = CreateStatusBarButton(QStringLiteral("TogglableStatusBarButton"));
    UpdateAspectText();
    BindStatusBarDualClick(aspect_ratio_button, [this, show_at]() {
        ShowEnumSettingMenu<Settings::AspectRatio>(
            this, aspect_ratio_button, Settings::values.aspect_ratio.GetValue(), false, {}, false,
            [this](Settings::AspectRatio val) {
                ApplyStatusBarSwitchableSetting(Settings::values.aspect_ratio, val,
                                                m_session_backup.is_active,
                                                m_session_backup.aspect_ratio, current_game_path,
                                                last_filename_booted);
                UpdateAspectText();
                ApplyDynamicSettingChange();
            },
            show_at);
    });

    // Setup Resolution Scale button
    res_scale_button = CreateStatusBarButton(QStringLiteral("TogglableStatusBarButton"));
    UpdateResScaleText();
    BindStatusBarDualClick(res_scale_button, [this, show_at]() {
        ShowEnumSettingMenu<Settings::ResolutionSetup>(
            this, res_scale_button, Settings::values.resolution_setup.GetValue(), false, {}, false,
            [this](Settings::ResolutionSetup val) {
                ApplyStatusBarSwitchableSetting(
                    Settings::values.resolution_setup, val, m_session_backup.is_active,
                    m_session_backup.resolution_setup, current_game_path, last_filename_booted);
                UpdateResScaleText();
                ApplyDynamicSettingChange();
                if (QtCommon::system && QtCommon::system->IsPoweredOn()) {
                    statusBar()->showMessage(
                        StormLang(
                            QStringLiteral("Масштаб разрешения изменен. Для предотвращения графических артефактов рекомендуется перезапуск игры."),
                            QStringLiteral("Resolution scale changed. Restarting the game is recommended to avoid visual artifacts."),
                            QStringLiteral("Auflösungsskalierung geändert. Ein Neustart des Spiels wird empfohlen."),
                            QStringLiteral("Échelle de résolution modifiée. Redémarrer le jeu est recommandé."),
                            QStringLiteral("分辨率缩放已更改。建议重新启动游戏以避免视觉伪影。"),
                            QStringLiteral("解像度スケールを変更しました。視覚的なアーティファクトを避けるためゲームの再起動をお勧めします。")),
                        6000);
                }
            },
            show_at);
    });

    // Setup VRAM Mode button
    vram_mode_button = CreateStatusBarButton(QStringLiteral("TogglableStatusBarButton"));
    UpdateVramText();
    BindStatusBarDualClick(vram_mode_button, [this, show_at]() {
        ShowEnumSettingMenu<Settings::VramUsageMode>(
            this, vram_mode_button, Settings::values.vram_usage_mode.GetValue(), false, {}, false,
            [this](Settings::VramUsageMode val) {
                ApplyStatusBarSwitchableSetting(
                    Settings::values.vram_usage_mode, val, m_session_backup.is_active,
                    m_session_backup.vram_usage_mode, current_game_path, last_filename_booted);
                UpdateVramText();
                ApplyDynamicSettingChange();
                if (QtCommon::system && QtCommon::system->IsPoweredOn()) {
                    statusBar()->showMessage(
                        StormLang(
                            QStringLiteral("Режим использования VRAM изменен. Полный бюджет видеопамяти применится при следующем запуске игры."),
                            QStringLiteral("VRAM usage mode changed. Full GPU memory budget will apply upon next game launch."),
                            QStringLiteral("VRAM-Nutzungsmodus geändert. Das vollständige GPU-Speicherbudget gilt beim nächsten Spielstart."),
                            QStringLiteral("Mode d'utilisation de la VRAM modifié. Le budget mémoire s'appliquera au prochain lancement."),
                            QStringLiteral("显存使用模式已更改。完整的显存预算将在下次启动游戏时生效。"),
                            QStringLiteral("VRAM使用モードを変更しました。完全なGPUメモリ割り当ては次回のゲーム起動時に適用されます。")),
                        6000);
                }
            },
            show_at);
    });

    // Setup Anisotropy button
    anisotropy_button = CreateStatusBarButton(QStringLiteral("TogglableStatusBarButton"));
    UpdateAnisotropyText();
    BindStatusBarDualClick(anisotropy_button, [this, show_at]() {
        ShowEnumSettingMenu<Settings::AnisotropyMode>(
            this, anisotropy_button, Settings::values.max_anisotropy.GetValue(), false, {}, false,
            [this](Settings::AnisotropyMode val) {
                ApplyStatusBarSwitchableSetting(
                    Settings::values.max_anisotropy, val, m_session_backup.is_active,
                    m_session_backup.max_anisotropy, current_game_path, last_filename_booted);
                UpdateAnisotropyText();
                ApplyDynamicSettingChange();
            },
            show_at);
    });

    // Setup Disk Shader Cache button
    disk_cache_button = CreateStatusBarButton(QStringLiteral("TogglableStatusBarButton"));
    UpdateDiskCacheText();
    BindStatusBarDualClick(disk_cache_button, [this]() {
        if (emulation_running) {
            const QString msg = StormLang(
                QStringLiteral("Кэш шейдеров на диске можно изменить только после остановки игры."),
                QStringLiteral("Disk shader cache can only be changed after stopping the game."));
            statusBar()->showMessage(msg, 3500);
            if (in_game_notification) {
                in_game_notification->ShowNotification(
                    QStringLiteral("STORM SWITCH"), msg, QColor(245, 158, 11), QString{}, 3000);
            }
            return;
        }
        ApplyStatusBarSwitchableSettingNoBackup(
            Settings::values.use_disk_shader_cache,
            !Settings::values.use_disk_shader_cache.GetValue(), current_game_path,
            last_filename_booted);
        UpdateDiskCacheText();
        ApplyDynamicSettingChange();
    });

    // Setup ASTC Decode button
    astc_decode_button = CreateStatusBarButton(QStringLiteral("TogglableStatusBarButton"));
    UpdateAstcDecodeText();
    BindStatusBarDualClick(astc_decode_button, [this, show_at]() {
        ShowEnumSettingMenu<Settings::AstcDecodeMode>(
            this, astc_decode_button, Settings::values.accelerate_astc.GetValue(),
            emulation_running, RestartRequiredLockHeader(), false,
            [this](Settings::AstcDecodeMode val) {
                ApplyStatusBarSwitchableSetting(
                    Settings::values.accelerate_astc, val, m_session_backup.is_active,
                    m_session_backup.accelerate_astc, current_game_path, last_filename_booted);
                UpdateAstcDecodeText();
                ApplyDynamicSettingChange();
            },
            show_at);
    });

    // Setup ASTC Recompress button
    astc_recompress_button = CreateStatusBarButton(QStringLiteral("TogglableStatusBarButton"));
    UpdateAstcRecompressText();
    BindStatusBarDualClick(astc_recompress_button, [this, show_at]() {
        ShowEnumSettingMenu<Settings::AstcRecompression>(
            this, astc_recompress_button, Settings::values.astc_recompression.GetValue(),
            emulation_running, RestartRequiredLockHeader(), false,
            [this](Settings::AstcRecompression val) {
                ApplyStatusBarSwitchableSetting(
                    Settings::values.astc_recompression, val, m_session_backup.is_active,
                    m_session_backup.astc_recompression, current_game_path, last_filename_booted);
                UpdateAstcRecompressText();
                ApplyDynamicSettingChange();
            },
            show_at);
    });
}

void MainWindow::InitializeStatusBarModeButtons() {
    auto sync_selected_game_addons = [this]() {
        if (m_current_addons_title_id == 0 && game_list) {
            const auto [tid, path] = game_list->GetSelectedGameInfo();
            if (tid != 0) {
                m_current_addons_title_id = tid;
                m_current_addons_game_path = path.toStdString();
                m_current_addons_game_name = QFileInfo(path).completeBaseName();
                return true;
            }
        }
        return false;
    };

    // Setup Addons button
    addons_status_button = CreateStatusBarButton(QStringLiteral("TogglableStatusBarButton"));
    UpdateAddonsStatusButton();
    connect(addons_status_button, &QPushButton::clicked, this, [this, sync_selected_game_addons] {
        if (sync_selected_game_addons()) {
            UpdateAddonsStatusButton(m_current_addons_title_id, m_current_addons_game_name);
        }
        ShowDLCDialog(m_current_addons_title_id, m_current_addons_game_name);
    });
    addons_status_button->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(addons_status_button, &QPushButton::customContextMenuRequested,
            [this, sync_selected_game_addons]() {
        if (sync_selected_game_addons()) {
            UpdateAddonsStatusButton(m_current_addons_title_id, m_current_addons_game_name);
        }
        QMenu context_menu(this);
        if (m_current_addons_title_id == 0) {
            auto* act = context_menu.addAction(StormLang(
                QStringLiteral("Игра не выбрана или не запущена"),
                QStringLiteral("No game selected or running"),
                QStringLiteral("Kein Spiel ausgewählt oder wird ausgeführt"),
                QStringLiteral("Aucun jeu sélectionné ou en cours d'exécution"),
                QStringLiteral("未选择或未运行游戏"),
                QStringLiteral("ゲームが選択されていないか実行されていません")));
            act->setIcon(StormIcons::Get(StormIcons::IconId::WarningTriangle, 16));
            act->setEnabled(false);
        } else {
            const FileSys::PatchManager patch_manager(
                m_current_addons_title_id, QtCommon::system->GetFileSystemController(),
                QtCommon::system->GetContentProvider());
            const auto patches = patch_manager.GetPatches();

            auto* title_act = context_menu.addAction(
                StormLang(QStringLiteral("Дополнения и патчи (ID: 0x%1)"),
                          QStringLiteral("Add-ons and Patches (ID: 0x%1)"),
                          QStringLiteral("Add-ons und Patches (ID: 0x%1)"),
                          QStringLiteral("Extensions et patchs (ID: 0x%1)"),
                          QStringLiteral("附加组件和补丁 (ID: 0x%1)"),
                          QStringLiteral("アドオンとパッチ (ID: 0x%1)"))
                    .arg(QStringLiteral("%1")
                             .arg(m_current_addons_title_id, 16, 16, QLatin1Char('0'))
                             .toUpper()));
            title_act->setIcon(StormIcons::Get(StormIcons::IconId::Mods, 16));
            title_act->setEnabled(false);
            context_menu.addSeparator();

            context_menu.addAction(
                StormLang(QStringLiteral("Открыть менеджер дополнений..."),
                          QStringLiteral("Open Add-ons Manager..."),
                          QStringLiteral("Add-ons-Manager öffnen..."),
                          QStringLiteral("Ouvrir le gestionnaire d'extensions..."),
                          QStringLiteral("打开附加组件管理器..."),
                          QStringLiteral("アドオンマネージャーを開く...")),
                [this] { ShowDLCDialog(m_current_addons_title_id, m_current_addons_game_name); })
                ->setIcon(StormIcons::Get(StormIcons::IconId::Folder, 16));

            context_menu.addAction(
                StormLang(QStringLiteral("Скопировать список дополнений"),
                          QStringLiteral("Copy Add-ons List"),
                          QStringLiteral("Add-ons-Liste kopieren"),
                          QStringLiteral("Copier la liste des extensions"),
                          QStringLiteral("复制附加组件列表"),
                          QStringLiteral("アドオンリストをコピー")),
                [this] {
                    CopyAddonsListToClipboard(m_current_addons_title_id, m_current_addons_game_name,
                                              statusBar());
                })
                ->setIcon(StormIcons::Get(StormIcons::IconId::TerminalLog, 16));

            context_menu.addSeparator();
            int addon_count = 0;
            for (const auto& patch : patches) {
                QString name = QString::fromStdString(patch.name);
                const QString ver = QString::fromStdString(patch.version);
                auto icon_id = StormIcons::IconId::PackageBox;
                if (patch.type == FileSys::PatchType::Update) {
                    icon_id = StormIcons::IconId::UpdateArrow;
                    name = StormLang(QStringLiteral("Обновление"), QStringLiteral("Update"),
                                     QStringLiteral("Update"), QStringLiteral("Mise à jour"),
                                     QStringLiteral("更新"), QStringLiteral("更新"));
                } else if (patch.type == FileSys::PatchType::DLC) {
                    icon_id = StormIcons::IconId::Mods;
                    name = QStringLiteral("DLC");
                } else if (patch.type == FileSys::PatchType::Mod) {
                    icon_id = StormIcons::IconId::TagLabel;
                }
                const QString text =
                    ver.isEmpty() ? name : QStringLiteral("%1: %2").arg(name, ver);
                QAction* act = context_menu.addAction(text);
                act->setIcon(StormIcons::Get(icon_id, 16));
                act->setCheckable(true);
                act->setChecked(patch.enabled);
                act->setEnabled(false);
                addon_count++;
            }
            if (addon_count == 0) {
                auto* empty_act = context_menu.addAction(StormLang(
                    QStringLiteral("Нет установленных дополнений"),
                    QStringLiteral("No add-ons installed"),
                    QStringLiteral("Keine Add-ons installiert"),
                    QStringLiteral("Aucune extension installée"),
                    QStringLiteral("未安装附加组件"),
                    QStringLiteral("アドオンがインストールされていません")));
                empty_act->setEnabled(false);
            }
            context_menu.addSeparator();
            context_menu.addAction(
                StormLang(QStringLiteral("Свойства игры (Управление дополнениями)..."),
                          QStringLiteral("Game properties (Manage add-ons)..."),
                          QStringLiteral("Spieleigenschaften (Add-ons verwalten)..."),
                          QStringLiteral("Propriétés du jeu (Gérer les extensions)..."),
                          QStringLiteral("游戏属性 (管理附加组件)..."),
                          QStringLiteral("ゲームのプロパティ (アドオンの管理)...")),
                [this] {
                    OpenPerGameConfiguration(m_current_addons_title_id, m_current_addons_game_path);
                })
                ->setIcon(StormIcons::Get(StormIcons::IconId::CustomizeGear, 16));
        }
        ShowMenuAtWidget(context_menu, addons_status_button);
    });

    // Setup GameFix / Quick Settings button
    gamefix_status_button = CreateStatusBarButton(QStringLiteral("TogglableStatusBarButton"));
    UpdateGameFixStatusButton();
    BindStatusBarDualClick(gamefix_status_button, [this, sync_selected_game_addons]() {
        sync_selected_game_addons();
        QMenu context_menu(this);
        const auto* profile = Core::GameFixDatabase::GetProfileByTitleOrPath(
            m_current_addons_title_id, m_current_addons_game_path);
        const QString header_text =
            profile != nullptr
                ? StormLang(QStringLiteral("Профиль: %1"), QStringLiteral("Profile: %1"),
                            QStringLiteral("Profil: %1"), QStringLiteral("Profil : %1"),
                            QStringLiteral("配置文件: %1"), QStringLiteral("プロファイル: %1"))
                      .arg(QString::fromStdString(profile->game_name))
                : StormLang(QStringLiteral("Быстрые настройки и Авто-исправление"),
                            QStringLiteral("Quick Settings and Auto-Fix"),
                            QStringLiteral("Schnelleinstellungen und Auto-Fix"),
                            QStringLiteral("Paramètres rapides et Auto-Fix"),
                            QStringLiteral("快捷设置与自动修复"),
                            QStringLiteral("クイック設定と自動修正"));
        auto* hdr = context_menu.addAction(header_text);
        hdr->setEnabled(false);
        context_menu.addSeparator();

        if (profile != nullptr) {
            context_menu.addAction(
                StormLang(QStringLiteral("Открыть диалог авто-исправления игры..."),
                          QStringLiteral("Open Game Auto-Fix Dialog..."),
                          QStringLiteral("Spiel-Auto-Fix-Dialog öffnen..."),
                          QStringLiteral("Ouvrir le dialogue d'auto-correction..."),
                          QStringLiteral("打开游戏自动修复对话框..."),
                          QStringLiteral("ゲーム自動修正ダイアログを開く...")),
                [this] {
                    ShowGameFixDialog(m_current_addons_title_id,
                                      QString::fromStdString(m_current_addons_game_path), true);
                    UpdateStatusButtons();
                })
                ->setIcon(StormIcons::Get(StormIcons::IconId::CustomizeGear, 16));
            context_menu.addSeparator();
        }

        AddToggleQuickFixAction(
            context_menu,
            StormLang(QStringLiteral("Генерация кадров LSFG (x2 FPS)"),
                      QStringLiteral("LSFG Frame Generation (x2 FPS)"),
                      QStringLiteral("LSFG-Bildgenerierung (x2 FPS)"),
                      QStringLiteral("Génération d'images LSFG (x2 FPS)"),
                      QStringLiteral("LSFG 帧生成 (x2 FPS)"),
                      QStringLiteral("LSFG フレーム生成 (x2 FPS)")),
            StormIcons::IconId::BoltLightning, Settings::values.frame_gen.GetValue(),
            [this]() {
                ApplyStatusBarSwitchableSetting(Settings::values.frame_gen,
                                                !Settings::values.frame_gen.GetValue(),
                                                m_session_backup.is_active,
                                                m_session_backup.frame_gen, current_game_path,
                                                last_filename_booted);
                UpdateStatusButtons();
                ApplyDynamicSettingChange();
            });

        AddToggleQuickFixAction(
            context_menu,
            StormLang(QStringLiteral("Блокировка динамического разрешения (100% DRS)"),
                      QStringLiteral("Dynamic Resolution Lock (100% DRS)"),
                      QStringLiteral("Dynamische Auflösungssperre (100% DRS)"),
                      QStringLiteral("Verrouillage de résolution dynamique (100% DRS)"),
                      QStringLiteral("动态分辨率锁定 (100% DRS)"),
                      QStringLiteral("動的解像度ロック (100% DRS)")),
            StormIcons::IconId::ResolutionScale, Settings::values.drs_resolution_lock.GetValue(),
            [this]() {
                ApplyStatusBarSwitchableSetting(
                    Settings::values.drs_resolution_lock,
                    !Settings::values.drs_resolution_lock.GetValue(), m_session_backup.is_active,
                    m_session_backup.drs_resolution_lock, current_game_path, last_filename_booted);
                UpdateStatusButtons();
                ApplyDynamicSettingChange();
            });

        AddToggleQuickFixAction(
            context_menu,
            StormLang(QStringLiteral("Реактивная очистка буферов (Reactive Flushing)"),
                      QStringLiteral("Reactive Buffer Flushing"),
                      QStringLiteral("Reaktives Puffer-Flushing"),
                      QStringLiteral("Vidage réactif des tampons"),
                      QStringLiteral("响应式缓冲刷新 (Reactive Flushing)"),
                      QStringLiteral("リアクティブフラッシング")),
            StormIcons::IconId::Refresh, Settings::values.use_reactive_flushing.GetValue(),
            [this]() {
                ApplyStatusBarSwitchableSetting(
                    Settings::values.use_reactive_flushing,
                    !Settings::values.use_reactive_flushing.GetValue(), m_session_backup.is_active,
                    m_session_backup.use_reactive_flushing, current_game_path,
                    last_filename_booted);
                UpdateStatusButtons();
                ApplyDynamicSettingChange();
            });

        AddToggleQuickFixAction(
            context_menu,
            StormLang(QStringLiteral("Обратное чтение буферов ГПУ (GPU Readback)"),
                      QStringLiteral("GPU Buffer Readback"),
                      QStringLiteral("GPU-Puffer-Readback"),
                      QStringLiteral("Lecture inverse des tampons GPU"),
                      QStringLiteral("GPU 缓冲回读 (Readback)"),
                      QStringLiteral("GPU バッファリードバック")),
            StormIcons::IconId::GpuAccuracy,
            Settings::values.enable_gpu_buffer_readback.GetValue(),
            [this]() {
                ApplyStatusBarSwitchableSetting(
                    Settings::values.enable_gpu_buffer_readback,
                    !Settings::values.enable_gpu_buffer_readback.GetValue(),
                    m_session_backup.is_active, m_session_backup.enable_gpu_buffer_readback,
                    current_game_path, last_filename_booted);
                UpdateStatusButtons();
                ApplyDynamicSettingChange();
            });

        AddToggleQuickFixAction(
            context_menu,
            StormLang(QStringLiteral("Защита свечения HDR (Fix Bloom Effects)"),
                      QStringLiteral("HDR Bloom Protection (Fix Bloom Effects)"),
                      QStringLiteral("HDR-Bloom-Schutz (Fix Bloom Effects)"),
                      QStringLiteral("Protection HDR Bloom"),
                      QStringLiteral("HDR 泛光修复 (Fix Bloom Effects)"),
                      QStringLiteral("HDR ブルーム保護")),
            StormIcons::IconId::TabShaders, Settings::values.fix_bloom_effects.GetValue(),
            [this]() {
                ApplyStatusBarSwitchableSetting(
                    Settings::values.fix_bloom_effects,
                    !Settings::values.fix_bloom_effects.GetValue(), m_session_backup.is_active,
                    m_session_backup.fix_bloom_effects, current_game_path, last_filename_booted);
                UpdateStatusButtons();
                ApplyDynamicSettingChange();
            });

        context_menu.addSeparator();
        AddToggleQuickFixAction(
            context_menu,
            StormLang(QStringLiteral("Авто-патч 3D-камеры под формат экрана (Auto Aspect Patch)"),
                      QStringLiteral("Auto-Patch 3D Camera Aspect Ratio"),
                      QStringLiteral("3D-Kamera-Seitenverhältnis automatisch patchen"),
                      QStringLiteral("Patch auto du format d'image 3D"),
                      QStringLiteral("自动修补 3D 摄像机宽高比（无拉伸）"),
                      QStringLiteral("3D カメラアスペクト比自動パッチ"),
                      QStringLiteral("تصحيح تلقائي لنسبة أبعاد الكاميرا 3D"),
                      QStringLiteral("Auto-parche de relación de aspecto 3D")),
            StormIcons::IconId::ViewGrid, Settings::values.auto_aspect_ratio_patch.GetValue(),
            [this]() {
                ApplyStatusBarSwitchableSettingNoBackup(
                    Settings::values.auto_aspect_ratio_patch,
                    !Settings::values.auto_aspect_ratio_patch.GetValue(), current_game_path,
                    last_filename_booted);
                UpdateStatusButtons();
                ApplyDynamicSettingChange();
            });

        AddToggleQuickFixAction(
            context_menu,
            StormLang(QStringLiteral("Авто-снятие лимита 30 FPS -> 60/120 FPS (Auto FPS Unlock)"),
                      QStringLiteral("Auto-Unlock 30 FPS Cap -> 60/120 FPS"),
                      QStringLiteral("30-FPS-Limit automatisch auf 60/120 FPS entsperren"),
                      QStringLiteral("Déverrouillage auto 30 FPS -> 60/120 FPS"),
                      QStringLiteral("自动解锁 30 FPS 限制 -> 60/120 FPS"),
                      QStringLiteral("30 FPS 制限を 60/120 FPS に自動解除"),
                      QStringLiteral("فتح قيد 30 إطاراً تلقائياً إلى 60/120 FPS"),
                      QStringLiteral("Auto-desbloqueo de 30 FPS -> 60/120 FPS")),
            StormIcons::IconId::SpeedLimit, Settings::values.auto_60fps_unlock.GetValue(),
            [this]() {
                const bool next = !Settings::values.auto_60fps_unlock.GetValue();
                ApplyStatusBarSwitchableSettingNoBackup(Settings::values.auto_60fps_unlock, next,
                                                        current_game_path, last_filename_booted);
                if (next) {
                    Settings::values.use_speed_limit.SetValue(true);
                    if (Settings::values.speed_limit.GetValue() < 100) {
                        Settings::values.speed_limit.SetValue(100);
                    }
                }
                UpdateStatusButtons();
                ApplyDynamicSettingChange();
            });

        AddToggleQuickFixAction(
            context_menu,
            StormLang(QStringLiteral("Авто-HDR10 (Inverse Tone Mapping)"),
                      QStringLiteral("Auto-HDR10 (Inverse Tone Mapping)"),
                      QStringLiteral("Auto-HDR10 (Inverses Tone Mapping)"),
                      QStringLiteral("Auto-HDR10 (Tone Mapping inverse)"),
                      QStringLiteral("自动 HDR10（逆色调映射）"),
                      QStringLiteral("自動 HDR10（逆トーンマッピング）"),
                      QStringLiteral("تقنية Auto-HDR10 التلقائية"),
                      QStringLiteral("Auto-HDR10 (Mapeo de tonos inverso)")),
            StormIcons::IconId::Camera, Settings::values.enable_hdr10.GetValue(), [this]() {
                ApplyStatusBarSwitchableSettingNoBackup(Settings::values.enable_hdr10,
                                                        !Settings::values.enable_hdr10.GetValue(),
                                                        current_game_path, last_filename_booted);
                UpdateStatusButtons();
                ApplyDynamicSettingChange();
            });

        if (m_session_backup.is_active) {
            context_menu.addSeparator();
            context_menu.addAction(
                StormLang(QStringLiteral("Сбросить настройки сессии к глобальным"),
                          QStringLiteral("Reset Session Settings to Global"),
                          QStringLiteral("Sitzungseinstellungen auf Global zurücksetzen"),
                          QStringLiteral("Réinitialiser la session aux paramètres globaux"),
                          QStringLiteral("将会话设置重置为全局"),
                          QStringLiteral("セッション設定をグローバルにリセット")),
                [this] {
                    m_session_backup.Restore();
                    m_session_backup.Capture();
                    Core::GameFixDatabase::SetFixesEnabled(false);
                    UpdateStatusButtons();
                    ApplyDynamicSettingChange();
                    statusBar()->showMessage(
                        StormLang(
                            QStringLiteral("Настройки текущей сессии сброшены к глобальным"),
                            QStringLiteral("Current session settings reset to global"),
                            QStringLiteral("Aktuelle Sitzungseinstellungen auf Global zurückgesetzt"),
                            QStringLiteral("Paramètres de session réinitialisés aux valeurs globales"),
                            QStringLiteral("当前会话设置已重置为全局"),
                            QStringLiteral("現在のセッション設定をグローバルにリセットしました")),
                        5000);
                })
                ->setIcon(StormIcons::Get(StormIcons::IconId::Refresh, 16));
        }

        ShowMenuAtWidget(context_menu, gamefix_status_button);
    });

    // Setup Refresh Button
    refresh_button = CreateStatusBarButton(QStringLiteral("RefreshButton"));
    refresh_button->setIcon(StormIcons::Get(StormIcons::IconId::Refresh, 15));
    UpdateRefreshButton();
    connect(refresh_button, &QPushButton::clicked, this, &MainWindow::OnGameListRefresh);

    // Setup Dock button
    dock_status_button = CreateStatusBarButton(QStringLiteral("DockingStatusBarButton"), true);
    UpdateDockedButton();
    BindStatusBarDualClick(dock_status_button, [this]() {
        QMenu context_menu(this);
        const auto cur_dock = Settings::values.use_docked_mode.GetValue();
        for (const auto& opt : GetSettingsEnumOptions<Settings::ConsoleMode>(this)) {
            auto* act = context_menu.addAction(opt.second, [this, opt] {
                if (opt.first != Settings::values.use_docked_mode.GetValue()) {
                    OnToggleDockedMode();
                }
            });
            act->setCheckable(true);
            act->setChecked(opt.first == cur_dock);
        }
        ShowMenuAtWidget(context_menu, dock_status_button);
        dock_status_button->repaint();
    });

    // Setup Airplane Mode button
    airplane_mode_button = CreateStatusBarButton(QStringLiteral("TogglableStatusBarButton"));
    UpdateAirplaneModeButton();
    BindStatusBarDualClick(airplane_mode_button, [this]() {
        ApplyStatusBarSwitchableSetting(Settings::values.airplane_mode,
                                        !Settings::values.airplane_mode.GetValue(),
                                        m_session_backup.is_active, m_session_backup.airplane_mode,
                                        current_game_path, last_filename_booted);
        UpdateAirplaneModeButton();
        ApplyDynamicSettingChange();
    });

    // Setup Speed Limit button
    speed_limit_button = CreateStatusBarButton(QStringLiteral("TogglableStatusBarButton"));
    UpdateSpeedLimitText();
    BindStatusBarDualClick(speed_limit_button, [this]() {
        QMenu context_menu(this);
        const bool use_limit = Settings::values.use_speed_limit.GetValue();
        const u16 speed_val = Settings::values.speed_limit.GetValue();
        for (const int pct : {100, 150, 200, 300}) {
            auto* act = context_menu.addAction(QStringLiteral("%1%").arg(pct), [this, pct] {
                Settings::values.use_speed_limit.SetValue(true);
                Settings::values.speed_limit.SetValue(static_cast<u16>(pct));
                UpdateSpeedLimitText();
                ApplyDynamicSettingChange();
            });
            act->setCheckable(true);
            act->setChecked(use_limit && speed_val == pct);
        }
        auto* act_unlimit = context_menu.addAction(
            StormLang(QStringLiteral("Без лимита скорости"), QStringLiteral("No speed limit"),
                      QStringLiteral("Keine Geschwindigkeitsbegrenzung"),
                      QStringLiteral("Aucune limite de vitesse"), QStringLiteral("无速度限制"),
                      QStringLiteral("速度制限なし")),
            [this] {
                Settings::values.use_speed_limit.SetValue(false);
                UpdateSpeedLimitText();
                ApplyDynamicSettingChange();
            });
        act_unlimit->setCheckable(true);
        act_unlimit->setChecked(!use_limit);
        ShowMenuAtWidget(context_menu, speed_limit_button);
    });

    // Setup Fullscreen button
    fullscreen_button = CreateStatusBarButton(QStringLiteral("TogglableStatusBarButton"));
    UpdateFullscreenButton();
    connect(fullscreen_button, &QPushButton::clicked, this, [this] {
        ui->action_Fullscreen->setChecked(!ui->action_Fullscreen->isChecked());
        ToggleFullscreen();
        UpdateFullscreenButton();
    });

    // Setup Mute button
    mute_button = CreateStatusBarButton(QStringLiteral("TogglableStatusBarButton"));
    UpdateMuteButton();
    connect(mute_button, &QPushButton::clicked, this, &MainWindow::OnMute);

    // Setup Footer Customize button
    footer_customize_button = CreateStatusBarButton(QStringLiteral("FooterCustomizeButton"));
    footer_customize_button->setIcon(StormIcons::Get(StormIcons::IconId::CustomizeGear, 16));
    footer_customize_button->setIconSize(QSize(16, 16));
    footer_customize_button->setToolTip(
        StormLang(QStringLiteral("Настройка отображения разделов и кнопок подвала"),
                  QStringLiteral("Customize footer sections and buttons display"),
                  QStringLiteral("Fußzeilenabschnitte und Schaltflächen anpassen"),
                  QStringLiteral("Personnaliser l'affichage des sections et boutons du pied de page"),
                  QStringLiteral("自定义底部栏分区与按钮显示"),
                  QStringLiteral("フッターのセクションとボタンの表示をカスタマイズ")));
    footer_customize_button->setFixedWidth(28);
    footer_customize_button->setMinimumHeight(32);
    // A-10: FooterCustomizeButton, StatusBarGroup capsules and StatusBarBtnRow are styled
    // once in the global application stylesheet via object names and [stormGroupIdx].
    connect(footer_customize_button, &QPushButton::clicked, this,
            &MainWindow::ShowFooterCustomizeMenu);
}
