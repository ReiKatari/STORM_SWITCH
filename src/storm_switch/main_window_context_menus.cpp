// SPDX-FileCopyrightText: Copyright 2026 STORM TEAM
// SPDX-License-Identifier: GPL-3.0-or-later

// A-09: MainWindow implementation split out of main_window.cpp (menus).
// Shared includes and helpers live in main_window_internal.h.

#include "storm_switch/main_window_internal.h"
#include "storm_switch/common/storm_icons.h"

void MainWindow::ShowFooterCustomizeMenu() {
    QMenu context_menu(this);
    context_menu.setTitle(StormLang(
        QStringLiteral("Настройка панели подвала"),
        QStringLiteral("Footer panel customization"),
        QStringLiteral("Anpassung der Fußzeile"),
        QStringLiteral("Personnalisation du pied de page"),
        QStringLiteral("底部栏设置"),
        QStringLiteral("フッターパネルの設定")
    ));

    auto* presets_hdr = context_menu.addAction(StormLang(
        QStringLiteral("--- БЫСТРЫЕ РЕЖИМЫ ПОДВАЛА ---"),
        QStringLiteral("--- QUICK FOOTER PRESETS ---"),
        QStringLiteral("--- SCHNELL-VORLAGEN ---"),
        QStringLiteral("--- PRÉRÉGLAGES RAPIDES ---"),
        QStringLiteral("--- 底部栏快速预设 ---"),
        QStringLiteral("--- クイックプリセット ---")
    ));
    presets_hdr->setEnabled(false);
    auto apply_footer_preset = [this](const std::string& preset) {
        for (auto* g : m_status_groups) {
            if (g) {
                g->setProperty("stormUserHidden", false);
                g->setVisible(true);
                for (auto* child : g->findChildren<QWidget*>()) {
                    child->setProperty("stormUserHidden", false);
                    child->setVisible(true);
                }
            }
        }
        UISettings::values.hidden_footer_items.SetValue(preset);
        LoadFooterSettings();
    };
    context_menu.addAction(StormLang(
        QStringLiteral("Компактный (Рекомендуется)"),
        QStringLiteral("Compact (Recommended)"),
        QStringLiteral("Kompakt (Empfohlen)"),
        QStringLiteral("Compact (Recommandé)"),
        QStringLiteral("紧凑模式（推荐）"),
        QStringLiteral("コンパクト（推奨）")
    ), [apply_footer_preset]() {
        apply_footer_preset("grp_4;fullscreen;cpu_acc;vsync;dma;gpu_fence;nvdec;aa;shader;aspect;vram;anisotropy;disk_cache;astc_decode;astc_recompress;airplane;mute");
    });
    context_menu.addAction(StormLang(
        QStringLiteral("Минимальный (Только главное)"),
        QStringLiteral("Minimal (Essentials only)"),
        QStringLiteral("Minimal (Nur Wichtigstes)"),
        QStringLiteral("Minimal (Essentiel)"),
        QStringLiteral("极简模式（仅核心项）"),
        QStringLiteral("ミニマル（主要項目のみ）")
    ), [apply_footer_preset]() {
        apply_footer_preset("grp_0;grp_1;grp_4;gpu_acc;cpu_acc;vsync;dma;gpu_fence;nvdec;aa;filter;shader;aspect;vram;anisotropy;disk_cache;astc_decode;astc_recompress;airplane;mute");
    });
    context_menu.addAction(StormLang(
        QStringLiteral("Полный (Все индикаторы)"),
        QStringLiteral("Full (All indicators)"),
        QStringLiteral("Vollständig (Alle Anzeigen)"),
        QStringLiteral("Complet (Tous les indicateurs)"),
        QStringLiteral("完整模式（所有指示器）"),
        QStringLiteral("フル表示（すべて）")
    ), [this]() {
        for (auto* g : m_status_groups) {
            if (g) {
                g->setProperty("stormUserHidden", false);
                g->setVisible(true);
                for (auto* child : g->findChildren<QWidget*>()) {
                    child->setProperty("stormUserHidden", false);
                    if (child == refresh_button && emulation_running) {
                        child->setVisible(false);
                        continue;
                    }
                    if (child == firmware_label && firmware_label->text().isEmpty()) {
                        child->setVisible(false);
                        continue;
                    }
                    child->setVisible(true);
                }
            }
        }
        UISettings::values.hidden_footer_items.SetValue("none");
        UpdateStatusBarResponsiveVisibility();
    });
    context_menu.addSeparator();
    auto* header_act = context_menu.addAction(StormLang(
        QStringLiteral("--- РАЗДЕЛЫ ПОДВАЛА ---"),
        QStringLiteral("--- FOOTER SECTIONS ---"),
        QStringLiteral("--- FUSSZEILEN-ABSCHNITTE ---"),
        QStringLiteral("--- SECTIONS DU PIED DE PAGE ---"),
        QStringLiteral("--- 底部栏分区 ---"),
        QStringLiteral("--- フッターセクション ---")
    ));
    header_act->setEnabled(false);

    struct GroupInfo {
        QString name;
        QWidget* widget;
        StormIcons::IconId icon;
    };

    const std::vector<GroupInfo> groups = {
        {StormLang(QStringLiteral("Раздел: Управление"), QStringLiteral("Section: Controls"), QStringLiteral("Abschnitt: Steuerung"), QStringLiteral("Section : Commandes"), QStringLiteral("分区: 控制"), QStringLiteral("セクション: 操作")), m_status_groups.size() > 0 ? m_status_groups[0] : nullptr, StormIcons::IconId::SecControls},
        {StormLang(QStringLiteral("Раздел: Дополнения"), QStringLiteral("Section: Add-ons"), QStringLiteral("Abschnitt: Add-ons"), QStringLiteral("Section : Extensions"), QStringLiteral("分区: 附加内容"), QStringLiteral("セクション: アドオン")), m_status_groups.size() > 1 ? m_status_groups[1] : nullptr, StormIcons::IconId::SecAddons},
        {StormLang(QStringLiteral("Раздел: Рендер"), QStringLiteral("Section: Render"), QStringLiteral("Abschnitt: Render"), QStringLiteral("Section : Rendu"), QStringLiteral("分区: 渲染"), QStringLiteral("セクション: レンダラー")), m_status_groups.size() > 2 ? m_status_groups[2] : nullptr, StormIcons::IconId::SecRender},
        {StormLang(QStringLiteral("Раздел: Графика"), QStringLiteral("Section: Graphics"), QStringLiteral("Abschnitt: Grafik"), QStringLiteral("Section : Graphismes"), QStringLiteral("分区: 图形"), QStringLiteral("セクション: グラフィックス")), m_status_groups.size() > 3 ? m_status_groups[3] : nullptr, StormIcons::IconId::SecGraphics},
        {StormLang(QStringLiteral("Раздел: ASTC"), QStringLiteral("Section: ASTC"), QStringLiteral("Abschnitt: ASTC"), QStringLiteral("Section : ASTC"), QStringLiteral("分区: ASTC"), QStringLiteral("セクション: ASTC")), m_status_groups.size() > 4 ? m_status_groups[4] : nullptr, StormIcons::IconId::SecAstc},
        {StormLang(QStringLiteral("Раздел: Режим"), QStringLiteral("Section: Mode"), QStringLiteral("Abschnitt: Modus"), QStringLiteral("Section : Mode"), QStringLiteral("分区: 模式"), QStringLiteral("セクション: モード")), m_status_groups.size() > 5 ? m_status_groups[5] : nullptr, StormIcons::IconId::SecMode},
        {StormLang(QStringLiteral("Раздел: Система"), QStringLiteral("Section: System"), QStringLiteral("Abschnitt: System"), QStringLiteral("Section : Système"), QStringLiteral("分区: 系统"), QStringLiteral("セクション: システム")), m_status_groups.size() > 6 ? m_status_groups[6] : nullptr, StormIcons::IconId::SecSystem},
        {StormLang(QStringLiteral("Раздел: Сеть"), QStringLiteral("Section: Network"), QStringLiteral("Abschnitt: Netzwerk"), QStringLiteral("Section : Réseau"), QStringLiteral("分区: 网络"), QStringLiteral("セクション: ネットワーク")), m_status_groups.size() > 7 ? m_status_groups[7] : nullptr, StormIcons::IconId::SecNetwork},
    };

    for (const auto& g : groups) {
        if (!g.widget) continue;
        auto* act = context_menu.addAction(g.name, [this, g] {
            const bool will_be_visible = g.widget->property("stormUserHidden").toBool();
            g.widget->setProperty("stormUserHidden", !will_be_visible);
            if (will_be_visible) {
                g.widget->setVisible(true);
                for (auto* child : g.widget->findChildren<QWidget*>()) {
                    child->setProperty("stormUserHidden", false);
                    if (child == refresh_button && emulation_running) {
                        child->setVisible(false);
                        continue;
                    }
                    if (child == firmware_label && firmware_label->text().isEmpty()) {
                        child->setVisible(false);
                        continue;
                    }
                    child->setVisible(true);
                }
            } else {
                g.widget->setVisible(false);
            }
            SaveFooterSettings();
            UpdateStatusBarResponsiveVisibility();
        });
        act->setIcon(StormIcons::Get(g.icon, 16));
        act->setCheckable(true);
        act->setChecked(!g.widget->property("stormUserHidden").toBool());
    }

    context_menu.addSeparator();
    QMenu* buttons_submenu = context_menu.addMenu(StormLang(
        QStringLiteral("Отдельные кнопки..."),
        QStringLiteral("Individual buttons..."),
        QStringLiteral("Einzelne Schaltflächen..."),
        QStringLiteral("Boutons individuels..."),
        QStringLiteral("单独按钮..."),
        QStringLiteral("個別ボタン...")
    ));

    struct ButtonInfo {
        QString name;
        QWidget* widget;
    };

    const std::vector<ButtonInfo> buttons = {
        {StormLang(QStringLiteral("Обновить список"), QStringLiteral("Refresh list"), QStringLiteral("Liste aktualisieren"), QStringLiteral("Actualiser la liste"), QStringLiteral("刷新列表"), QStringLiteral("リストを更新")), refresh_button},
        {StormLang(QStringLiteral("Дополнения"), QStringLiteral("Add-ons"), QStringLiteral("Add-ons"), QStringLiteral("Add-ons"), QStringLiteral("附加内容"), QStringLiteral("アドオン")), addons_status_button},
        {StormLang(QStringLiteral("Полный экран"), QStringLiteral("Fullscreen"), QStringLiteral("Vollbild"), QStringLiteral("Plein écran"), QStringLiteral("全屏"), QStringLiteral("全画面")), fullscreen_button},
        {StormLang(QStringLiteral("Рендер API"), QStringLiteral("Render API"), QStringLiteral("Render-API"), QStringLiteral("API de rendu"), QStringLiteral("渲染 API"), QStringLiteral("レンダー API")), renderer_status_button},
        {StormLang(QStringLiteral("Точность ГПУ"), QStringLiteral("GPU accuracy"), QStringLiteral("GPU-Genauigkeit"), QStringLiteral("Précision GPU"), QStringLiteral("GPU 精度"), QStringLiteral("GPU 精度")), gpu_accuracy_button},
        {StormLang(QStringLiteral("Точность ЦП"), QStringLiteral("CPU accuracy"), QStringLiteral("CPU-Genauigkeit"), QStringLiteral("Précision CPU"), QStringLiteral("CPU 精度"), QStringLiteral("CPU 精度")), cpu_accuracy_button},
        {StormLang(QStringLiteral("VSync"), QStringLiteral("VSync"), QStringLiteral("VSync"), QStringLiteral("VSync"), QStringLiteral("垂直同步"), QStringLiteral("垂直同期")), vsync_mode_button},
        {StormLang(QStringLiteral("DMA"), QStringLiteral("DMA"), QStringLiteral("DMA"), QStringLiteral("DMA"), QStringLiteral("DMA"), QStringLiteral("DMA")), dma_accuracy_button},
        {StormLang(QStringLiteral("Барьеры ГПУ"), QStringLiteral("GPU fences"), QStringLiteral("GPU-Fences"), QStringLiteral("Barrières GPU"), QStringLiteral("GPU 栅栏"), QStringLiteral("GPU フェンス")), gpu_fence_button},
        {StormLang(QStringLiteral("NVDEC"), QStringLiteral("NVDEC"), QStringLiteral("NVDEC"), QStringLiteral("NVDEC"), QStringLiteral("NVDEC"), QStringLiteral("NVDEC")), nvdec_status_button},
        {StormLang(QStringLiteral("Сглаживание"), QStringLiteral("Anti-aliasing"), QStringLiteral("Kantenglättung"), QStringLiteral("Anticrénelage"), QStringLiteral("抗锯齿"), QStringLiteral("アンチエイリアス")), aa_status_button},
        {StormLang(QStringLiteral("Фильтр масштабирования"), QStringLiteral("Scaling filter"), QStringLiteral("Skalierungsfilter"), QStringLiteral("Filtre de mise à l'échelle"), QStringLiteral("缩放过滤器"), QStringLiteral("スケーリングフィルター")), filter_status_button},
        {StormLang(QStringLiteral("Соотношение сторон"), QStringLiteral("Aspect ratio"), QStringLiteral("Seitenverhältnis"), QStringLiteral("Format d'image"), QStringLiteral("宽高比"), QStringLiteral("アスペクト比")), aspect_ratio_button},
        {StormLang(QStringLiteral("Масштаб разрешения"), QStringLiteral("Resolution scale"), QStringLiteral("Auflösungsskalierung"), QStringLiteral("Échelle de résolution"), QStringLiteral("分辨率缩放"), QStringLiteral("解像度スケール")), res_scale_button},
        {StormLang(QStringLiteral("VRAM"), QStringLiteral("VRAM"), QStringLiteral("VRAM"), QStringLiteral("VRAM"), QStringLiteral("显存"), QStringLiteral("ビデオメモリ")), vram_mode_button},
        {StormLang(QStringLiteral("Анизотропия"), QStringLiteral("Anisotropy"), QStringLiteral("Anisotropie"), QStringLiteral("Anisotropie"), QStringLiteral("各向异性"), QStringLiteral("異方性")), anisotropy_button},
        {StormLang(QStringLiteral("Кэш шейдеров"), QStringLiteral("Shader cache"), QStringLiteral("Shader-Cache"), QStringLiteral("Cache de shaders"), QStringLiteral("着色器缓存"), QStringLiteral("シェーダーキャッシュ")), disk_cache_button},
        {StormLang(QStringLiteral("Декодер ASTC"), QStringLiteral("ASTC decode"), QStringLiteral("ASTC-Dekodierung"), QStringLiteral("Décodage ASTC"), QStringLiteral("ASTC 解码"), QStringLiteral("ASTC デコード")), astc_decode_button},
        {StormLang(QStringLiteral("Пересжатие ASTC"), QStringLiteral("ASTC recompress"), QStringLiteral("ASTC-Rekompression"), QStringLiteral("Recompression ASTC"), QStringLiteral("ASTC 重压缩"), QStringLiteral("ASTC 再圧縮")), astc_recompress_button},
        {StormLang(QStringLiteral("Режим ТВ / Портативный"), QStringLiteral("Docked / Handheld"), QStringLiteral("Dock- / Handheld-Modus"), QStringLiteral("Mode TV / Portable"), QStringLiteral("底座 / 掌机模式"), QStringLiteral("ドック / 携帯モード")), dock_status_button},
        {StormLang(QStringLiteral("Режим полёта"), QStringLiteral("Airplane mode"), QStringLiteral("Flugmodus"), QStringLiteral("Mode avion"), QStringLiteral("飞行模式"), QStringLiteral("機内モード")), airplane_mode_button},
        {StormLang(QStringLiteral("Лимит скорости"), QStringLiteral("Speed limit"), QStringLiteral("Geschwindigkeitsbegrenzung"), QStringLiteral("Limite de vitesse"), QStringLiteral("速度限制"), QStringLiteral("速度制限")), speed_limit_button},
        {StormLang(QStringLiteral("Громкость"), QStringLiteral("Volume"), QStringLiteral("Lautstärke"), QStringLiteral("Volume"), QStringLiteral("音量"), QStringLiteral("音量")), volume_button},
        {StormLang(QStringLiteral("Отключение звука"), QStringLiteral("Mute sound"), QStringLiteral("Stummschaltung"), QStringLiteral("Couper le son"), QStringLiteral("静音"), QStringLiteral("消音")), mute_button},
        {StormLang(QStringLiteral("Прошивка"), QStringLiteral("Firmware"), QStringLiteral("Firmware"), QStringLiteral("Firmware"), QStringLiteral("固件"), QStringLiteral("ファームウェア")), firmware_label},
    };

    for (const auto& b : buttons) {
        if (!b.widget) continue;
        auto* act = buttons_submenu->addAction(b.name, [this, b] {
            const bool will_be_visible = b.widget->property("stormUserHidden").toBool();
            b.widget->setProperty("stormUserHidden", !will_be_visible);
            if (b.widget == refresh_button && emulation_running) {
                b.widget->setVisible(false);
            } else if (b.widget == firmware_label && firmware_label->text().isEmpty()) {
                b.widget->setVisible(false);
            } else {
                b.widget->setVisible(will_be_visible);
            }
            SaveFooterSettings();
            UpdateStatusBarResponsiveVisibility();
        });
        act->setCheckable(true);
        act->setChecked(!b.widget->property("stormUserHidden").toBool());
    }

    context_menu.addSeparator();
    context_menu.addAction(StormLang(
        QStringLiteral("Показать все разделы и элементы"),
        QStringLiteral("Show all sections and elements"),
        QStringLiteral("Alle Abschnitte und Elemente anzeigen"),
        QStringLiteral("Afficher toutes les sections et éléments"),
        QStringLiteral("显示所有分区和元素"),
        QStringLiteral("すべてのセクションと要素を表示")
    ), [this, groups, buttons] {
        for (const auto& g : groups) {
            if (g.widget) {
                g.widget->setProperty("stormUserHidden", false);
                g.widget->setVisible(true);
                for (auto* child : g.widget->findChildren<QWidget*>()) {
                    child->setProperty("stormUserHidden", false);
                    if (child == refresh_button && emulation_running) {
                        child->setVisible(false);
                        continue;
                    }
                    if (child == firmware_label && firmware_label->text().isEmpty()) {
                        child->setVisible(false);
                        continue;
                    }
                    child->setVisible(true);
                }
            }
        }
        for (const auto& b : buttons) {
            if (b.widget) {
                b.widget->setProperty("stormUserHidden", false);
                if (b.widget == refresh_button && emulation_running) {
                    b.widget->setVisible(false);
                } else if (b.widget == firmware_label && firmware_label->text().isEmpty()) {
                    b.widget->setVisible(false);
                } else {
                    b.widget->setVisible(true);
                }
            }
        }
        UISettings::values.hidden_footer_items.SetValue("");
        SaveFooterSettings();
        UpdateStatusBarResponsiveVisibility();
    });

    if (sender() == footer_customize_button && footer_customize_button) {
        ShowMenuAtWidget(context_menu, footer_customize_button);
    } else {
        context_menu.exec(QCursor::pos());
    }
}

void MainWindow::ShowGroupMenu(int group_index, QWidget* group_widget) {
    if (group_index == 1) {
        if (m_current_addons_title_id == 0 && game_list) {
            const auto [tid, path] = game_list->GetSelectedGameInfo();
            if (tid != 0) {
                m_current_addons_title_id = tid;
                m_current_addons_game_path = path.toStdString();
                m_current_addons_game_name = QFileInfo(path).completeBaseName();
                UpdateAddonsStatusButton(m_current_addons_title_id, m_current_addons_game_name);
            }
        }
        ShowDLCDialog(m_current_addons_title_id, m_current_addons_game_name);
        return;
    }
    QMenu context_menu(this);
    if (group_index == 4) {
        auto* header_act = context_menu.addAction(StormLang(
            QStringLiteral("Управление текстурами ASTC"), QStringLiteral("ASTC Texture Management"),
            QStringLiteral("ASTC-Texturverwaltung"), QStringLiteral("Gestion des textures ASTC"),
            QStringLiteral("ASTC 纹理管理"), QStringLiteral("ASTC テクスチャ管理")));
        header_act->setIcon(StormIcons::Get(StormIcons::IconId::SecAstc, 16));
        header_act->setEnabled(false);
        context_menu.addSeparator();

        auto* decode_menu = context_menu.addMenu(StormLang(
            QStringLiteral("Метод декодирования ASTC"), QStringLiteral("ASTC Decode Method"),
            QStringLiteral("ASTC-Dekodiermethode"), QStringLiteral("Méthode de décodage ASTC"),
            QStringLiteral("ASTC 解码方式"), QStringLiteral("ASTC デコード方法")));
        decode_menu->setIcon(StormIcons::Get(StormIcons::IconId::AstcDecode, 16));
        const auto cur_dec = Settings::values.accelerate_astc.GetValue();
        const auto dec_options = GetSettingsEnumOptions<Settings::AstcDecodeMode>(this);
        for (const auto& opt : dec_options) {
            auto* act = decode_menu->addAction(opt.second, [this, opt] {
                ApplyStatusBarSwitchableSetting(Settings::values.accelerate_astc, opt.first,
                                                m_session_backup, m_session_backup.accelerate_astc,
                                                current_game_path);
                UpdateAstcDecodeText();
                ApplyDynamicSettingChange();
            });
            act->setCheckable(true);
            act->setChecked(opt.first == cur_dec);
        }

        auto* recomp_menu = context_menu.addMenu(StormLang(
            QStringLiteral("Пересжатие ASTC"), QStringLiteral("ASTC Recompression"),
            QStringLiteral("ASTC-Rekompression"), QStringLiteral("Recompression ASTC"),
            QStringLiteral("ASTC 重新压缩"), QStringLiteral("ASTC 再圧縮")));
        recomp_menu->setIcon(StormIcons::Get(StormIcons::IconId::AstcRecompress, 16));
        const auto cur_rec = Settings::values.astc_recompression.GetValue();
        const auto rec_options = GetSettingsEnumOptions<Settings::AstcRecompression>(this);
        for (const auto& opt : rec_options) {
            auto* act = recomp_menu->addAction(opt.second, [this, opt] {
                ApplyStatusBarSwitchableSetting(Settings::values.astc_recompression, opt.first,
                                                m_session_backup, m_session_backup.astc_recompression,
                                                current_game_path);
                UpdateAstcRecompressText();
                ApplyDynamicSettingChange();
            });
            act->setCheckable(true);
            act->setChecked(opt.first == cur_rec);
        }
    } else if (group_index == 2) {
        auto* header_act = context_menu.addAction(StormLang(
            QStringLiteral("Параметры рендера"), QStringLiteral("Render Settings"),
            QStringLiteral("Rendereinstellungen"), QStringLiteral("Paramètres de rendu"),
            QStringLiteral("渲染设置"), QStringLiteral("レンダラー設定")));
        header_act->setIcon(StormIcons::Get(StormIcons::IconId::SecRender, 16));
        header_act->setEnabled(false);
        context_menu.addSeparator();

        auto* api_menu = context_menu.addMenu(StormLang(
            QStringLiteral("Графический API"), QStringLiteral("Graphics API"),
            QStringLiteral("Grafik-API"), QStringLiteral("API graphique"),
            QStringLiteral("图形 API"), QStringLiteral("グラフィックス API")));
        api_menu->setIcon(StormIcons::Get(StormIcons::IconId::Vulkan, 16));
        const auto cur_api = Settings::values.renderer_backend.GetValue();
        const auto api_options = GetSettingsEnumOptions<Settings::RendererBackend>(this);
        for (const auto& pair : api_options) {
            auto* act = api_menu->addAction(pair.second, [this, pair] {
                ApplyStatusBarSwitchableSettingNoBackup(Settings::values.renderer_backend, pair.first,
                                                        current_game_path);
                UpdateAPIText();
                ApplyDynamicSettingChange();
            });
            act->setCheckable(true);
            act->setChecked(pair.first == cur_api);
        }

        auto* gpu_acc_menu = context_menu.addMenu(StormLang(
            QStringLiteral("Точность GPU"), QStringLiteral("GPU Accuracy"),
            QStringLiteral("GPU-Genauigkeit"), QStringLiteral("Précision GPU"),
            QStringLiteral("GPU 精度"), QStringLiteral("GPU 精度")));
        gpu_acc_menu->setIcon(StormIcons::Get(StormIcons::IconId::GpuAccuracy, 16));
        const auto cur_gpu_acc = Settings::values.gpu_accuracy.GetValue();
        const auto gpu_acc_options = GetSettingsEnumOptions<Settings::GpuAccuracy>(this);
        for (const auto& pair : gpu_acc_options) {
            auto* act = gpu_acc_menu->addAction(pair.second, [this, pair] {
                ApplyStatusBarSwitchableSetting(Settings::values.gpu_accuracy, pair.first,
                                                m_session_backup, m_session_backup.gpu_accuracy,
                                                current_game_path);
                UpdateGPUAccuracyButton();
                ApplyDynamicSettingChange();
            });
            act->setCheckable(true);
            act->setChecked(pair.first == cur_gpu_acc);
        }

        auto* cpu_acc_menu = context_menu.addMenu(StormLang(
            QStringLiteral("Точность CPU"), QStringLiteral("CPU Accuracy"),
            QStringLiteral("CPU-Genauigkeit"), QStringLiteral("Précision CPU"),
            QStringLiteral("CPU 精度"), QStringLiteral("CPU 精度")));
        cpu_acc_menu->setIcon(StormIcons::Get(StormIcons::IconId::CatCpu, 16));
        const auto cur_cpu = Settings::values.cpu_accuracy.GetValue();
        const auto cpu_options = GetSettingsEnumOptions<Settings::CpuAccuracy>(this);
        for (const auto& opt : cpu_options) {
            auto* act = cpu_acc_menu->addAction(opt.second, [this, opt] {
                ApplyStatusBarSwitchableSetting(Settings::values.cpu_accuracy, opt.first,
                                                m_session_backup, m_session_backup.cpu_accuracy,
                                                current_game_path);
                UpdateCpuAccuracyText();
                ApplyDynamicSettingChange();
            });
            act->setCheckable(true);
            act->setChecked(opt.first == cur_cpu);
        }

        auto* vsync_menu = context_menu.addMenu(StormLang(
            QStringLiteral("Синхронизация кадров"), QStringLiteral("Frame Synchronization"),
            QStringLiteral("Bildsynchronisation"), QStringLiteral("Synchronisation des images"),
            QStringLiteral("帧同步"), QStringLiteral("フレーム同期")));
        vsync_menu->setIcon(StormIcons::Get(StormIcons::IconId::Frametime, 16));
        const auto cur_vsync = Settings::values.vsync_mode.GetValue();
        const u32 supported_mask =
            Settings::values.supported_present_modes_mask.load(std::memory_order_relaxed);
        const s32 active_raw =
            Settings::values.active_present_mode.load(std::memory_order_relaxed);
        const bool has_active =
            active_raw >= 0 && active_raw <= static_cast<s32>(Settings::VSyncMode::FifoRelaxed);
        const auto vsync_options = GetSettingsVSyncOptions();
        for (const auto& opt : vsync_options) {
            const bool supported =
                supported_mask == 0 || ((supported_mask & (1u << static_cast<u32>(opt.first))) != 0);
            QString label = opt.second;
            if (!supported) {
                label += StormLang(QStringLiteral(" (не поддерживается)"),
                                   QStringLiteral(" (unsupported)"),
                                   QStringLiteral(" (nicht unterstützt)"),
                                   QStringLiteral(" (non pris en charge)"),
                                   QStringLiteral(" (不支持)"),
                                   QStringLiteral(" (非対応)"));
            } else if (has_active && static_cast<Settings::VSyncMode>(active_raw) == opt.first &&
                       opt.first != cur_vsync) {
                label += StormLang(QStringLiteral(" (активно)"),
                                   QStringLiteral(" (active)"),
                                   QStringLiteral(" (aktiv)"),
                                   QStringLiteral(" (actif)"),
                                   QStringLiteral(" (当前生效)"),
                                   QStringLiteral(" (有効)"));
            }
            auto* act = vsync_menu->addAction(label, [this, opt] {
                ApplyStatusBarSwitchableSettingNoBackup(Settings::values.vsync_mode, opt.first,
                                                        current_game_path);
                UpdateVSyncText();
                ApplyDynamicSettingChange();
            });
            act->setCheckable(true);
            act->setChecked(opt.first == cur_vsync);
            act->setEnabled(supported);
        }

        auto* nvdec_menu = context_menu.addMenu(StormLang(
            QStringLiteral("Декодирование видео"), QStringLiteral("Video Decoding"),
            QStringLiteral("Videodekodierung"), QStringLiteral("Décodage vidéo"),
            QStringLiteral("视频解码"), QStringLiteral("ビデオデコード")));
        nvdec_menu->setIcon(StormIcons::Get(StormIcons::IconId::Camera, 16));
        const auto cur_nvdec = Settings::values.nvdec_emulation.GetValue();
        const auto nvdec_options = GetSettingsEnumOptions<Settings::NvdecEmulation>(this);
        for (const auto& opt : nvdec_options) {
            auto* act = nvdec_menu->addAction(opt.second, [this, opt] {
                ApplyStatusBarSwitchableSetting(Settings::values.nvdec_emulation, opt.first,
                                                m_session_backup, m_session_backup.nvdec_emulation,
                                                current_game_path);
                UpdateNvdecText();
                ApplyDynamicSettingChange();
            });
            act->setCheckable(true);
            act->setChecked(opt.first == cur_nvdec);
        }

        auto* dma_menu = context_menu.addMenu(StormLang(
            QStringLiteral("Точность DMA"), QStringLiteral("DMA Accuracy"),
            QStringLiteral("DMA-Genauigkeit"), QStringLiteral("Précision DMA"),
            QStringLiteral("DMA 精度"), QStringLiteral("DMA 精度")));
        dma_menu->setIcon(StormIcons::Get(StormIcons::IconId::Chip, 16));
        const auto cur_dma = Settings::values.dma_accuracy.GetValue();
        const auto dma_options = GetSettingsEnumOptions<Settings::DmaAccuracy>(this);
        for (const auto& item : dma_options) {
            auto* act = dma_menu->addAction(item.second, [this, item] {
                ApplyStatusBarSwitchableSetting(Settings::values.dma_accuracy, item.first,
                                                m_session_backup, m_session_backup.dma_accuracy,
                                                current_game_path);
                UpdateDmaText();
                ApplyDynamicSettingChange();
            });
            act->setCheckable(true);
            act->setChecked(item.first == cur_dma);
        }

        auto* fence_menu = context_menu.addMenu(StormLang(
            QStringLiteral("Поведение барьеров ГПУ"), QStringLiteral("GPU Fence Behavior"),
            QStringLiteral("GPU-Fence-Verhalten"), QStringLiteral("Comportement des barrières GPU"),
            QStringLiteral("GPU 栅栏行为"), QStringLiteral("GPU フェンス動作")));
        fence_menu->setIcon(StormIcons::Get(StormIcons::IconId::ShieldCheck, 16));
        const auto cur_fence = Settings::values.gpu_fence_behavior.GetValue();
        const auto fence_options = GetSettingsEnumOptions<Settings::GpuFenceBehavior>(this);
        for (const auto& item : fence_options) {
            auto* act = fence_menu->addAction(item.second, [this, item] {
                ApplyStatusBarSwitchableSetting(Settings::values.gpu_fence_behavior, item.first,
                                                m_session_backup, m_session_backup.gpu_fence_behavior,
                                                current_game_path);
                UpdateGpuFenceText();
                ApplyDynamicSettingChange();
            });
            act->setCheckable(true);
            act->setChecked(item.first == cur_fence);
        }

        auto* pacing_menu = context_menu.addMenu(StormLang(
            QStringLiteral("Тайминг кадров"), QStringLiteral("Frame Pacing"),
            QStringLiteral("Frame-Pacing"), QStringLiteral("Synchronisation des images"),
            QStringLiteral("帧步调"), QStringLiteral("フレームペーシング")));
        pacing_menu->setIcon(StormIcons::Get(StormIcons::IconId::SpeedLimit, 16));
        const auto cur_pacing = Settings::values.frame_pacing_mode.GetValue();
        const auto pacing_options = GetSettingsEnumOptions<Settings::FramePacingMode>(this);
        for (const auto& item : pacing_options) {
            auto* act = pacing_menu->addAction(item.second, [this, item] {
                ApplyStatusBarSwitchableSetting(Settings::values.frame_pacing_mode, item.first,
                                                m_session_backup, m_session_backup.frame_pacing_mode,
                                                current_game_path);
                ApplyDynamicSettingChange();
            });
            act->setCheckable(true);
            act->setChecked(item.first == cur_pacing);
        }
    } else if (group_index == 3) {
        auto* header_act = context_menu.addAction(StormLang(
            QStringLiteral("Графика и масштабирование"), QStringLiteral("Graphics and Scaling"),
            QStringLiteral("Grafik und Skalierung"), QStringLiteral("Graphismes et mise à l'échelle"),
            QStringLiteral("图形与缩放"), QStringLiteral("グラフィックスとスケーリング")));
        header_act->setIcon(StormIcons::Get(StormIcons::IconId::SecGraphics, 16));
        header_act->setEnabled(false);
        context_menu.addSeparator();

        auto* res_menu = context_menu.addMenu(StormLang(
            QStringLiteral("Разрешение"), QStringLiteral("Resolution"),
            QStringLiteral("Auflösung"), QStringLiteral("Résolution"),
            QStringLiteral("分辨率"), QStringLiteral("解像度")));
        res_menu->setIcon(StormIcons::Get(StormIcons::IconId::ResolutionScale, 16));
        const auto cur_res = Settings::values.resolution_setup.GetValue();
        const auto res_options = GetSettingsEnumOptions<Settings::ResolutionSetup>(this);
        for (const auto& opt : res_options) {
            auto* act = res_menu->addAction(opt.second, [this, opt] {
                ApplyStatusBarSwitchableSetting(Settings::values.resolution_setup, opt.first,
                                                m_session_backup, m_session_backup.resolution_setup,
                                                current_game_path);
                UpdateResScaleText();
                ApplyDynamicSettingChange();
                if (QtCommon::system && QtCommon::system->IsPoweredOn()) {
                    statusBar()->showMessage(StormLang(
                        QStringLiteral("Масштаб разрешения изменен. Для предотвращения графических артефактов рекомендуется перезапуск игры."),
                        QStringLiteral("Resolution scale changed. Restarting the game is recommended to avoid visual artifacts."),
                        QStringLiteral("Auflösungsskalierung geändert. Ein Neustart des Spiels wird empfohlen."),
                        QStringLiteral("Échelle de résolution modifiée. Redémarrer le jeu est recommandé."),
                        QStringLiteral("分辨率缩放已更改。建议重新启动游戏以避免视觉伪影。"),
                        QStringLiteral("解像度スケールを変更しました。視覚的なアーティファクトを避けるためゲームの再起動をお勧めします。")
                    ), 6000);
                }
            });
            act->setCheckable(true);
            act->setChecked(opt.first == cur_res);
        }

        auto* aspect_menu = context_menu.addMenu(StormLang(
            QStringLiteral("Соотношение сторон"), QStringLiteral("Aspect Ratio"),
            QStringLiteral("Seitenverhältnis"), QStringLiteral("Format d'image"),
            QStringLiteral("宽高比"), QStringLiteral("アスペクト比")));
        aspect_menu->setIcon(StormIcons::Get(StormIcons::IconId::ViewGrid, 16));
        const auto cur_aspect = Settings::values.aspect_ratio.GetValue();
        const auto aspect_options = GetSettingsEnumOptions<Settings::AspectRatio>(this);
        for (const auto& opt : aspect_options) {
            auto* act = aspect_menu->addAction(opt.second, [this, opt] {
                ApplyStatusBarSwitchableSetting(Settings::values.aspect_ratio, opt.first,
                                                m_session_backup, m_session_backup.aspect_ratio,
                                                current_game_path);
                UpdateAspectText();
                ApplyDynamicSettingChange();
            });
            act->setCheckable(true);
            act->setChecked(opt.first == cur_aspect);
        }

        auto* vram_menu = context_menu.addMenu(StormLang(
            QStringLiteral("Видеопамять"), QStringLiteral("Video Memory"),
            QStringLiteral("Videospeicher"), QStringLiteral("Mémoire vidéo"),
            QStringLiteral("显存"), QStringLiteral("ビデオメモリ")));
        vram_menu->setIcon(StormIcons::Get(StormIcons::IconId::RamChip, 16));
        const auto cur_vram = Settings::values.vram_usage_mode.GetValue();
        const auto vram_options = GetSettingsEnumOptions<Settings::VramUsageMode>(this);
        for (const auto& opt : vram_options) {
            auto* act = vram_menu->addAction(opt.second, [this, opt] {
                ApplyStatusBarSwitchableSetting(Settings::values.vram_usage_mode, opt.first,
                                                m_session_backup, m_session_backup.vram_usage_mode,
                                                current_game_path);
                UpdateVramText();
                ApplyDynamicSettingChange();
                if (QtCommon::system && QtCommon::system->IsPoweredOn()) {
                    statusBar()->showMessage(StormLang(
                        QStringLiteral("Режим использования VRAM изменен. Полный бюджет видеопамяти применится при следующем запуске игры."),
                        QStringLiteral("VRAM usage mode changed. Full GPU memory budget will apply upon next game launch."),
                        QStringLiteral("VRAM-Nutzungsmodus geändert. Das vollständige GPU-Speicherbudget gilt beim nächsten Spielstart."),
                        QStringLiteral("Mode d'utilisation de la VRAM modifié. Le budget mémoire s'appliquera au prochain lancement."),
                        QStringLiteral("显存使用模式已更改。完整的显存预算将在下次启动游戏时生效。"),
                        QStringLiteral("VRAM使用モードを変更しました。完全なGPUメモリ割り当ては次回のゲーム起動時に適用されます。")
                    ), 6000);
                }
            });
            act->setCheckable(true);
            act->setChecked(opt.first == cur_vram);
        }

        auto* aniso_menu = context_menu.addMenu(StormLang(
            QStringLiteral("Анизотропная фильтрация"), QStringLiteral("Anisotropic Filtering"),
            QStringLiteral("Anisotrope Filterung"), QStringLiteral("Filtrage anisotrope"),
            QStringLiteral("各向异性过滤"), QStringLiteral("異方性フィルタリング")));
        aniso_menu->setIcon(StormIcons::Get(StormIcons::IconId::CatGraphics, 16));
        const auto cur_aniso = Settings::values.max_anisotropy.GetValue();
        const auto aniso_options = GetSettingsEnumOptions<Settings::AnisotropyMode>(this);
        for (const auto& opt : aniso_options) {
            auto* act = aniso_menu->addAction(opt.second, [this, opt] {
                ApplyStatusBarSwitchableSetting(Settings::values.max_anisotropy, opt.first,
                                                m_session_backup, m_session_backup.max_anisotropy,
                                                current_game_path);
                UpdateAnisotropyText();
                ApplyDynamicSettingChange();
            });
            act->setCheckable(true);
            act->setChecked(opt.first == cur_aniso);
        }

        auto* aa_menu = context_menu.addMenu(StormLang(
            QStringLiteral("Сглаживание"), QStringLiteral("Anti-Aliasing"),
            QStringLiteral("Kantenglättung"), QStringLiteral("Anticrénelage"),
            QStringLiteral("抗锯齿"), QStringLiteral("アンチエイリアス")));
        aa_menu->setIcon(StormIcons::Get(StormIcons::IconId::AntiAliasing, 16));
        const auto cur_aa = Settings::values.anti_aliasing.GetValue();
        const auto aa_options = GetSettingsEnumOptions<Settings::AntiAliasing>(this);
        for (const auto& pair : aa_options) {
            auto* act = aa_menu->addAction(pair.second, [this, pair] {
                ApplyStatusBarSwitchableSetting(Settings::values.anti_aliasing, pair.first,
                                                m_session_backup, m_session_backup.anti_aliasing,
                                                current_game_path);
                UpdateAAText();
                ApplyDynamicSettingChange();
            });
            act->setCheckable(true);
            act->setChecked(pair.first == cur_aa);
        }

        auto* filter_menu = context_menu.addMenu(StormLang(
            QStringLiteral("Фильтрация масштабирования"), QStringLiteral("Scaling Filter"),
            QStringLiteral("Skalierungsfilter"), QStringLiteral("Filtre de mise à l'échelle"),
            QStringLiteral("缩放过滤器"), QStringLiteral("スケーリングフィルター")));
        filter_menu->setIcon(StormIcons::Get(StormIcons::IconId::UpscaleFilter, 16));
        const auto cur_filter = Settings::values.scaling_filter.GetValue();
        const auto filter_options = GetSettingsEnumOptions<Settings::ScalingFilter>(this);
        for (const auto& pair : filter_options) {
            auto* act = filter_menu->addAction(pair.second, [this, pair] {
                ApplyStatusBarSwitchableSetting(Settings::values.scaling_filter, pair.first,
                                                m_session_backup, m_session_backup.scaling_filter,
                                                current_game_path);
                UpdateFilterText();
                ApplyDynamicSettingChange();
            });
            act->setCheckable(true);
            act->setChecked(pair.first == cur_filter);
        }
        if (cur_filter == Settings::ScalingFilter::Fsr || cur_filter == Settings::ScalingFilter::Fsr3 || cur_filter == Settings::ScalingFilter::Fsr31) {
            filter_menu->addSeparator();
            auto* mode_header = filter_menu->addAction(StormLang11(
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
            const auto quality_options = GetSettingsEnumOptions<Settings::Fsr2QualityMode>(this);
            for (const auto& q_opt : quality_options) {
                auto* q_act = filter_menu->addAction(QStringLiteral("   ") + q_opt.second, [this, q_opt] {
                    ApplyStatusBarSwitchableSetting(Settings::values.fsr2_quality_mode, q_opt.first,
                                                    m_session_backup, m_session_backup.fsr2_quality_mode,
                                                    current_game_path);
                    ApplyDynamicSettingChange();
                });
                q_act->setCheckable(true);
                q_act->setChecked(q_opt.first == cur_mode);
            }
        }

        context_menu.addAction(StormLang(
            QStringLiteral("Шейдеры постобработки (RetroArch)..."), QStringLiteral("Post-Processing Shaders (RetroArch)..."),
            QStringLiteral("Post-Processing-Shader (RetroArch)..."), QStringLiteral("Shaders de post-traitement (RetroArch)..."),
            QStringLiteral("后处理着色器 (RetroArch)..."), QStringLiteral("ポストプロセスシェーダー (RetroArch)...")), [this] {
            if (shader_status_button) {
                shader_status_button->click();
            }
        })->setIcon(StormIcons::Get(StormIcons::IconId::TabShaders, 16));

        auto* disk_act = context_menu.addAction(StormLang(
            QStringLiteral("Кэш шейдеров на диске"), QStringLiteral("Disk Shader Cache"),
            QStringLiteral("Festplatten-Shader-Cache"), QStringLiteral("Cache de shaders sur disque"),
            QStringLiteral("磁盘着色器缓存"), QStringLiteral("ディスクシェーダーキャッシュ")), [this] {
            ApplyStatusBarSwitchableSettingNoBackup(
                Settings::values.use_disk_shader_cache,
                !Settings::values.use_disk_shader_cache.GetValue(), current_game_path);
            UpdateDiskCacheText();
            ApplyDynamicSettingChange();
        });
        disk_act->setIcon(StormIcons::Get(StormIcons::IconId::SaveDisk, 16));
        disk_act->setCheckable(true);
        disk_act->setChecked(Settings::values.use_disk_shader_cache.GetValue());
    } else if (group_index == 5) {
        auto* header_act = context_menu.addAction(StormLang(
            QStringLiteral("Режимы работы консоли"), QStringLiteral("Console Operation Modes"),
            QStringLiteral("Konsolen-Betriebsmodi"), QStringLiteral("Modes de fonctionnement de la console"),
            QStringLiteral("主机运行模式"), QStringLiteral("本体の動作モード")));
        header_act->setIcon(StormIcons::Get(StormIcons::IconId::SecMode, 16));
        header_act->setEnabled(false);
        context_menu.addSeparator();

        auto* dock_menu = context_menu.addMenu(StormLang(
            QStringLiteral("Режим док-станции"), QStringLiteral("Docked Mode"),
            QStringLiteral("Dock-Modus"), QStringLiteral("Mode station d'accueil"),
            QStringLiteral("底座模式"), QStringLiteral("ドックモード")));
        dock_menu->setIcon(StormIcons::Get(StormIcons::IconId::Docked, 16));
        const auto cur_dock = Settings::values.use_docked_mode.GetValue();
        const auto dock_options = GetSettingsEnumOptions<Settings::ConsoleMode>(this);
        for (const auto& pair : dock_options) {
            auto* act = dock_menu->addAction(pair.second, [this, pair] {
                if (pair.first != Settings::values.use_docked_mode.GetValue()) {
                    OnToggleDockedMode();
                }
            });
            act->setCheckable(true);
            act->setChecked(pair.first == cur_dock);
        }

        auto* speed_menu = context_menu.addMenu(StormLang(
            QStringLiteral("Ограничение скорости"), QStringLiteral("Speed Limit"),
            QStringLiteral("Geschwindigkeitsbegrenzung"), QStringLiteral("Limite de vitesse"),
            QStringLiteral("速度限制"), QStringLiteral("速度制限")));
        speed_menu->setIcon(StormIcons::Get(StormIcons::IconId::SpeedLimit, 16));
        for (const int pct : {100, 150, 200, 300}) {
            speed_menu->addAction(QStringLiteral("%1%").arg(pct), [this, pct] {
                ApplyStatusBarSwitchableSettingNoBackup(Settings::values.use_speed_limit, true, current_game_path);
                ApplyStatusBarSwitchableSettingNoBackup(Settings::values.speed_limit, static_cast<u16>(pct), current_game_path);
                UpdateSpeedLimitText();
                ApplyDynamicSettingChange();
            });
        }
        speed_menu->addAction(StormLang(
            QStringLiteral("Без лимита скорости"), QStringLiteral("No Speed Limit"),
            QStringLiteral("Keine Geschwindigkeitsbegrenzung"), QStringLiteral("Pas de limite de vitesse"),
            QStringLiteral("无速度限制"), QStringLiteral("速度制限なし")), [this] {
            ApplyStatusBarSwitchableSettingNoBackup(Settings::values.use_speed_limit, false, current_game_path);
            UpdateSpeedLimitText();
            ApplyDynamicSettingChange();
        });

        auto* airplane_act = context_menu.addAction(StormLang(
            QStringLiteral("Режим полёта"), QStringLiteral("Airplane Mode"),
            QStringLiteral("Flugmodus"), QStringLiteral("Mode avion"),
            QStringLiteral("飞行模式"), QStringLiteral("機内モード")), [this] {
            ApplyStatusBarSwitchableSetting(Settings::values.airplane_mode, !Settings::values.airplane_mode.GetValue(),
                                            m_session_backup, m_session_backup.airplane_mode, current_game_path);
            UpdateAirplaneModeButton();
            ApplyDynamicSettingChange();
        });
        airplane_act->setIcon(StormIcons::Get(StormIcons::IconId::NetworkOffline, 16));
        airplane_act->setCheckable(true);
        airplane_act->setChecked(Settings::values.airplane_mode.GetValue());

        auto* mute_act = context_menu.addAction(StormLang(
            QStringLiteral("Отключить звук"), QStringLiteral("Mute Audio"),
            QStringLiteral("Ton stummschalten"), QStringLiteral("Couper le son"),
            QStringLiteral("静音"), QStringLiteral("消音")), [this] {
            OnMute();
        });
        mute_act->setIcon(StormIcons::Get(StormIcons::IconId::VolumeMute, 16));
        mute_act->setCheckable(true);
        mute_act->setChecked(Settings::values.audio_muted.GetValue());
    } else if (group_index == 0) {
        context_menu.addAction(StormLang(
            QStringLiteral("Обновить список игр"), QStringLiteral("Refresh Game List"),
            QStringLiteral("Spielliste aktualisieren"), QStringLiteral("Actualiser la liste des jeux"),
            QStringLiteral("刷新游戏列表"), QStringLiteral("ゲームリストを更新")),
            this, &MainWindow::OnGameListRefresh)->setIcon(StormIcons::Get(StormIcons::IconId::Refresh, 16));
        context_menu.addAction(StormLang(
            QStringLiteral("Полноэкранный режим"), QStringLiteral("Fullscreen"),
            QStringLiteral("Vollbild"), QStringLiteral("Plein écran"),
            QStringLiteral("全屏模式"), QStringLiteral("フルスクリーン")), this, [this] {
            ui->action_Fullscreen->setChecked(!ui->action_Fullscreen->isChecked());
            ToggleFullscreen();
            UpdateFullscreenButton();
        })->setIcon(StormIcons::Get(StormIcons::IconId::TabUi, 16));
    } else if (group_index == 6) {
        auto* header_act = context_menu.addAction(StormLang(
            QStringLiteral("Системные компоненты"), QStringLiteral("System Components"),
            QStringLiteral("Systemkomponenten"), QStringLiteral("Composants système"),
            QStringLiteral("系统组件"), QStringLiteral("システムコンポーネント")));
        header_act->setIcon(StormIcons::Get(StormIcons::IconId::SecSystem, 16));
        header_act->setEnabled(false);
        context_menu.addSeparator();
        context_menu.addAction(StormLang(
            QStringLiteral("Онлайн-установка прошивки из сети..."), QStringLiteral("Online Install Firmware from Network..."),
            QStringLiteral("Online-Firmware-Installation aus dem Netzwerk..."), QStringLiteral("Installation en ligne du firmware depuis le réseau..."),
            QStringLiteral("从网络在线安装固件..."), QStringLiteral("ネットワークからファームウェアをオンラインインストール...")),
            this, &MainWindow::OnInstallFirmwareOnline)->setIcon(StormIcons::Get(StormIcons::IconId::DownloadArrow, 16));
        context_menu.addAction(StormLang(
            QStringLiteral("Установить прошивку из ZIP..."), QStringLiteral("Install Firmware from ZIP..."),
            QStringLiteral("Firmware aus ZIP installieren..."), QStringLiteral("Installer le firmware depuis un ZIP..."),
            QStringLiteral("从 ZIP 安装固件..."), QStringLiteral("ZIP からファームウェアをインストール...")),
            this, &MainWindow::OnInstallFirmwareFromZIP)->setIcon(StormIcons::Get(StormIcons::IconId::PackageBox, 16));
        context_menu.addAction(StormLang(
            QStringLiteral("Установить прошивку из папки..."), QStringLiteral("Install Firmware from Folder..."),
            QStringLiteral("Firmware aus Ordner installieren..."), QStringLiteral("Installer le firmware depuis un dossier..."),
            QStringLiteral("从文件夹安装固件..."), QStringLiteral("フォルダからファームウェアをインストール...")),
            this, &MainWindow::OnInstallFirmware)->setIcon(StormIcons::Get(StormIcons::IconId::Folder, 16));
        context_menu.addSeparator();
        context_menu.addAction(StormLang(
            QStringLiteral("Онлайн-установка ключей из сети..."), QStringLiteral("Online Install Keys from Network..."),
            QStringLiteral("Online-Schlüssel-Installation aus dem Netzwerk..."), QStringLiteral("Installation en ligne des clés depuis le réseau..."),
            QStringLiteral("从网络在线安装密钥..."), QStringLiteral("ネットワークからキーをオンラインインストール...")),
            this, &MainWindow::OnInstallKeysOnline)->setIcon(StormIcons::Get(StormIcons::IconId::DownloadArrow, 16));
        context_menu.addAction(StormLang(
            QStringLiteral("Установить ключи из ZIP..."), QStringLiteral("Install Keys from ZIP..."),
            QStringLiteral("Schlüssel aus ZIP installieren..."), QStringLiteral("Installer les clés depuis un ZIP..."),
            QStringLiteral("从 ZIP 安装密钥..."), QStringLiteral("ZIP からキーをインストール...")),
            this, &MainWindow::OnInstallKeysFromZIP)->setIcon(StormIcons::Get(StormIcons::IconId::KeyLock, 16));
        context_menu.addAction(StormLang(
            QStringLiteral("Установить ключи из файла (prod.keys)..."), QStringLiteral("Install Decryption Keys (prod.keys)..."),
            QStringLiteral("Entschlüsselungsschlüssel installieren (prod.keys)..."), QStringLiteral("Installer les clés de déchiffrement (prod.keys)..."),
            QStringLiteral("从文件安装解密密钥 (prod.keys)..."), QStringLiteral("ファイルから復号キーをインストール (prod.keys)...")),
            this, &MainWindow::OnInstallDecryptionKeys)->setIcon(StormIcons::Get(StormIcons::IconId::KeyLock, 16));
        context_menu.addSeparator();
        context_menu.addAction(StormLang(
            QStringLiteral("Открыть папку NAND..."), QStringLiteral("Open NAND Folder..."),
            QStringLiteral("NAND-Ordner öffnen..."), QStringLiteral("Ouvrir le dossier NAND..."),
            QStringLiteral("打开 NAND 文件夹..."), QStringLiteral("NAND フォルダを開く...")),
            this, &MainWindow::OnOpenNANDFolder)->setIcon(StormIcons::Get(StormIcons::IconId::Folder, 16));
    } else if (group_index == 7) {
        auto* header_act = context_menu.addAction(StormLang(
            QStringLiteral("Сетевые функции"), QStringLiteral("Network Features"),
            QStringLiteral("Netzwerkfunktionen"), QStringLiteral("Fonctions réseau"),
            QStringLiteral("网络功能"), QStringLiteral("ネットワーク機能")));
        header_act->setIcon(StormIcons::Get(StormIcons::IconId::SecNetwork, 16));
        header_act->setEnabled(false);
        context_menu.addSeparator();
        context_menu.addAction(StormLang(
            QStringLiteral("Мультиплеер (обзор комнат)..."), QStringLiteral("Multiplayer (Browse Rooms)..."),
            QStringLiteral("Mehrspieler (Räume durchsuchen)..."), QStringLiteral("Multijoueur (parcourir les salons)..."),
            QStringLiteral("多人游戏 (浏览房间)..."), QStringLiteral("マルチプレイヤー (ルーム閲覧)...")),
            multiplayer_state, &MultiplayerState::OnOpenNetworkRoom)->setIcon(StormIcons::Get(StormIcons::IconId::NetworkOnline, 16));
        context_menu.addAction(StormLang(
            QStringLiteral("Прямое подключение к комнате..."), QStringLiteral("Direct Connect to Room..."),
            QStringLiteral("Direktverbindung zum Raum..."), QStringLiteral("Connexion directe au salon..."),
            QStringLiteral("直接连接到房间..."), QStringLiteral("ルームに直接接続...")),
            multiplayer_state, &MultiplayerState::OnDirectConnectToRoom)->setIcon(StormIcons::Get(StormIcons::IconId::CloudSync, 16));
        context_menu.addAction(StormLang(
            QStringLiteral("Настройки сети..."), QStringLiteral("Network Settings..."),
            QStringLiteral("Netzwerkeinstellungen..."), QStringLiteral("Paramètres réseau..."),
            QStringLiteral("网络设置..."), QStringLiteral("ネットワーク設定...")), this, [this] {
            OnConfigure();
        })->setIcon(StormIcons::Get(StormIcons::IconId::CustomizeGear, 16));
    }
    context_menu.addSeparator();
    context_menu.addAction(StormLang(
        QStringLiteral("Настроить подвал..."), QStringLiteral("Customize Footer..."),
        QStringLiteral("Fußzeile anpassen..."), QStringLiteral("Personnaliser le pied de page..."),
        QStringLiteral("自定义底部栏..."), QStringLiteral("フッターのカスタマイズ...")),
        this, &MainWindow::ShowFooterCustomizeMenu)->setIcon(StormIcons::Get(StormIcons::IconId::CustomizeGear, 16));

    ShowMenuAtWidget(context_menu, group_widget);
}

void MainWindow::ShowFirmwareContextMenu() {
    QMenu context_menu(this);
    auto* header = context_menu.addAction(StormLang(
        QStringLiteral("Прошивка и ключи Nintendo Switch"), QStringLiteral("Nintendo Switch Firmware and Keys"),
        QStringLiteral("Nintendo Switch Firmware und Schlüssel"), QStringLiteral("Firmware et clés Nintendo Switch"),
        QStringLiteral("Nintendo Switch 固件与密钥"), QStringLiteral("Nintendo Switch ファームウェアとキー")));
    header->setIcon(StormIcons::Get(StormIcons::IconId::Firmware, 16));
    header->setEnabled(false);
    context_menu.addSeparator();
    context_menu.addAction(StormLang(
        QStringLiteral("Онлайн-установка прошивки из сети..."), QStringLiteral("Online Install Firmware from Network..."),
        QStringLiteral("Online-Firmware-Installation aus dem Netzwerk..."), QStringLiteral("Installation en ligne du firmware depuis le réseau..."),
        QStringLiteral("从网络在线安装固件..."), QStringLiteral("ネットワークからファームウェアをオンラインインストール...")),
        this, &MainWindow::OnInstallFirmwareOnline)->setIcon(StormIcons::Get(StormIcons::IconId::DownloadArrow, 16));
    context_menu.addAction(StormLang(
        QStringLiteral("Установить прошивку из ZIP..."), QStringLiteral("Install Firmware from ZIP..."),
        QStringLiteral("Firmware aus ZIP installieren..."), QStringLiteral("Installer le firmware depuis un ZIP..."),
        QStringLiteral("从 ZIP 安装固件..."), QStringLiteral("ZIP からファームウェアをインストール...")),
        this, &MainWindow::OnInstallFirmwareFromZIP)->setIcon(StormIcons::Get(StormIcons::IconId::PackageBox, 16));
    context_menu.addAction(StormLang(
        QStringLiteral("Установить прошивку из папки..."), QStringLiteral("Install Firmware from Folder..."),
        QStringLiteral("Firmware aus Ordner installieren..."), QStringLiteral("Installer le firmware depuis un dossier..."),
        QStringLiteral("从文件夹安装固件..."), QStringLiteral("フォルダからファームウェアをインストール...")),
        this, &MainWindow::OnInstallFirmware)->setIcon(StormIcons::Get(StormIcons::IconId::Folder, 16));
    context_menu.addSeparator();
    context_menu.addAction(StormLang(
        QStringLiteral("Онлайн-установка ключей из сети..."), QStringLiteral("Online Install Keys from Network..."),
        QStringLiteral("Online-Schlüssel-Installation aus dem Netzwerk..."), QStringLiteral("Installation en ligne des clés depuis le réseau..."),
        QStringLiteral("从网络在线安装密钥..."), QStringLiteral("ネットワークからキーをオンラインインストール...")),
        this, &MainWindow::OnInstallKeysOnline)->setIcon(StormIcons::Get(StormIcons::IconId::DownloadArrow, 16));
    context_menu.addAction(StormLang(
        QStringLiteral("Установить ключи из ZIP..."), QStringLiteral("Install Keys from ZIP..."),
        QStringLiteral("Schlüssel aus ZIP installieren..."), QStringLiteral("Installer les clés depuis un ZIP..."),
        QStringLiteral("从 ZIP 安装密钥..."), QStringLiteral("ZIP からキーをインストール...")),
        this, &MainWindow::OnInstallKeysFromZIP)->setIcon(StormIcons::Get(StormIcons::IconId::KeyLock, 16));
    context_menu.addAction(StormLang(
        QStringLiteral("Установить ключи из файла (prod.keys)..."), QStringLiteral("Install Decryption Keys (prod.keys)..."),
        QStringLiteral("Entschlüsselungsschlüssel installieren (prod.keys)..."), QStringLiteral("Installer les clés de déchiffrement (prod.keys)..."),
        QStringLiteral("从文件安装解密密钥 (prod.keys)..."), QStringLiteral("ファイルから復号キーをインストール (prod.keys)...")),
        this, &MainWindow::OnInstallDecryptionKeys)->setIcon(StormIcons::Get(StormIcons::IconId::KeyLock, 16));
    context_menu.addSeparator();
    context_menu.addAction(StormLang(
        QStringLiteral("Открыть папку NAND..."), QStringLiteral("Open NAND Folder..."),
        QStringLiteral("NAND-Ordner öffnen..."), QStringLiteral("Ouvrir le dossier NAND..."),
        QStringLiteral("打开 NAND 文件夹..."), QStringLiteral("NAND フォルダを開く...")),
        this, &MainWindow::OnOpenNANDFolder)->setIcon(StormIcons::Get(StormIcons::IconId::Folder, 16));
    if (firmware_label && firmware_label->isVisible()) {
        ShowMenuAtWidget(context_menu, firmware_label);
    } else {
        context_menu.exec(QCursor::pos());
    }
}

void MainWindow::ShowDLCDialog(u64 title_id, const QString& game_name) {
    if (title_id == 0) {
        QMessageBox::information(this, QStringLiteral("STORM SWITCH"), StormLang(
            QStringLiteral("Нет выделенной или запущенной игры."),
            QStringLiteral("No selected or running game."),
            QStringLiteral("Kein ausgewähltes oder laufendes Spiel."),
            QStringLiteral("Aucun jeu sélectionné ou en cours d'exécution."),
            QStringLiteral("没有选中或正在运行的游戏。"),
            QStringLiteral("選択中または実行中のゲームがありません。")
        ));
        return;
    }

    const FileSys::PatchManager patch_manager(title_id, QtCommon::system->GetFileSystemController(), QtCommon::system->GetContentProvider());
    const auto patches = patch_manager.GetPatches();
    const auto& provider = QtCommon::system->GetContentProvider();
    TitleDB::TitleDatabase::Instance().WaitLoaded(std::chrono::milliseconds(3000));

    const int parent_width = this->width();
    const int parent_height = this->height();
    const int target_width = std::clamp(static_cast<int>(parent_width * 0.92), 760, 1800);
    const int target_height = std::clamp(static_cast<int>(parent_height * 0.88), 520, 1080);

    QDialog dlg(this);
    dlg.setWindowTitle(StormLang(
        QStringLiteral("STORM SWITCH - Менеджер дополнений"),
        QStringLiteral("STORM SWITCH - Add-ons Manager"),
        QStringLiteral("STORM SWITCH - Add-ons-Manager"),
        QStringLiteral("STORM SWITCH - Gestionnaire d'extensions"),
        QStringLiteral("STORM SWITCH - 附加组件管理器"),
        QStringLiteral("STORM SWITCH - アドオンマネージャー")
    ));
    dlg.resize(target_width, target_height);
    dlg.setMinimumSize(680, 460);
    const StormTheme::Palette pal = StormTheme::GetThemePalette();
    dlg.setProperty("_stormDialogThemed", true);
    dlg.setStyleSheet(StormDesign::BuildDialogStylesheet(pal) + QStringLiteral(
        "QPushButton#CopyBtn { background-color: %1; color: %2; border: 1px solid %2; border-radius: 6px; padding: 5px 12px; font-weight: 600; }"
        "QPushButton#CopyBtn:hover { background-color: %2; color: %3; }"
        "QPushButton#CopyBtn:pressed { background-color: %4; color: %5; border-color: %4; }"
        "QPushButton#CopyBtn:focus { border: 1.5px solid %2; outline: none; }"
    ).arg(pal.card, pal.accent, StormTheme::ContrastTextForHex(pal.accent),
          pal.accentHover, StormTheme::ContrastTextForHex(pal.accentHover)));

    auto* main_layout = new QVBoxLayout(&dlg);
    main_layout->setContentsMargins(18, 18, 18, 18);
    main_layout->setSpacing(12);

    QString full_display_name;
    if (!m_current_addons_game_path.empty()) {
        const QFileInfo fi(QString::fromStdString(m_current_addons_game_path));
        full_display_name = fi.completeBaseName();
    }
    if (full_display_name.isEmpty()) {
        full_display_name = game_name.isEmpty() ? QString::fromStdString(fmt::format("{:016X}", title_id)) : game_name;
    }

    const QString tid_str = QString::fromStdString(fmt::format("{:016X}", title_id));

    QString base_clean_name;
    const auto base_tdb = TitleDB::TitleDatabase::Instance().Lookup(title_id);
    if (base_tdb.has_value() && !base_tdb->name.empty()) {
        base_clean_name = QString::fromStdString(base_tdb->name).trimmed();
    }
    if (base_clean_name.isEmpty() && !game_name.isEmpty()) {
        base_clean_name = game_name.trimmed();
    }

    const auto tdb_dlcs = TitleDB::TitleDatabase::Instance().GetDlcs(title_id);

    auto clean_item_name = [&](QString raw_name) -> QString {
        raw_name = raw_name.trimmed();
        if (raw_name.isEmpty()) return QString{};

        if (!base_clean_name.isEmpty()) {
            if (raw_name.startsWith(base_clean_name, Qt::CaseInsensitive)) {
                raw_name = raw_name.mid(base_clean_name.length()).trimmed();
            } else {
                const QStringList parts = base_clean_name.split(QRegularExpression(QStringLiteral(R"([:\-])")), Qt::SkipEmptyParts);
                for (const auto& part : parts) {
                    const QString trimmed_part = part.trimmed();
                    if (trimmed_part.length() >= 4) {
                        const int idx = raw_name.indexOf(trimmed_part, 0, Qt::CaseInsensitive);
                        if (idx >= 0) {
                            raw_name.remove(idx, trimmed_part.length());
                            raw_name = raw_name.trimmed();
                        }
                    }
                }
            }
        }

        if (raw_name.startsWith(QLatin1Char('T')) && raw_name.length() > 1 && (raw_name[1] == QLatin1Char(':') || raw_name[1] == QLatin1Char(' '))) {
            raw_name = raw_name.mid(1).trimmed();
        }

        while (!raw_name.isEmpty() && (raw_name.startsWith(QLatin1Char(':')) ||
                                       raw_name.startsWith(QLatin1Char('-')) ||
                                       raw_name.startsWith(QLatin1Char('|')) ||
                                       raw_name.startsWith(QLatin1Char('~')) ||
                                       raw_name.startsWith(QLatin1Char(' ')))) {
            raw_name = raw_name.mid(1).trimmed();
        }
        return raw_name;
    };

    auto resolve_dlc_name = [&](u64 dlc_tid, int dlc_order, const QString& nacp_fallback = QString{}) -> QString {
        const int dlc_num = static_cast<int>(dlc_tid & 0x7FF);
        const int num_to_show = dlc_order > 0 ? dlc_order : (dlc_num > 0 ? dlc_num : 1);

        const auto tdb = TitleDB::TitleDatabase::Instance().Lookup(dlc_tid);
        if (tdb.has_value() && !tdb->name.empty()) {
            QString name_str = QString::fromStdString(tdb->name).trimmed();
            QString cleaned = clean_item_name(name_str);
            if (!cleaned.isEmpty()) return cleaned;
            return name_str;
        }

        const std::string d_hex = fmt::format("{:016X}", dlc_tid);
        for (const auto& d : tdb_dlcs) {
            if (d.id == d_hex && !d.name.empty()) {
                QString name_str = QString::fromStdString(d.name).trimmed();
                QString cleaned = clean_item_name(name_str);
                if (!cleaned.isEmpty()) return cleaned;
                return name_str;
            }
        }

        if (dlc_order > 0 && dlc_order <= static_cast<int>(tdb_dlcs.size())) {
            const auto& d = tdb_dlcs[dlc_order - 1];
            if (!d.name.empty()) {
                QString name_str = QString::fromStdString(d.name).trimmed();
                QString cleaned = clean_item_name(name_str);
                if (!cleaned.isEmpty()) return cleaned;
                return name_str;
            }
        }

        if (!nacp_fallback.trimmed().isEmpty()) {
            const QString cleaned = clean_item_name(nacp_fallback);
            if (!cleaned.isEmpty()) return cleaned;
            return nacp_fallback;
        }

        return tr("Дополнение #%1").arg(num_to_show);
    };

    auto resolve_dlc_desc = [&](u64 dlc_tid, int dlc_order) -> QString {
        const auto tdb = TitleDB::TitleDatabase::Instance().Lookup(dlc_tid);
        if (tdb.has_value() && !tdb->description.empty()) {
            const QString desc = QString::fromStdString(tdb->description).trimmed();
            if (!base_tdb.has_value() || desc != QString::fromStdString(base_tdb->description).trimmed()) {
                return desc;
            }
        }
        if (dlc_order > 0 && dlc_order <= static_cast<int>(tdb_dlcs.size())) {
            const auto& d = tdb_dlcs[dlc_order - 1];
            if (!d.description.empty()) {
                const QString desc = QString::fromStdString(d.description).trimmed();
                if (!base_tdb.has_value() || desc != QString::fromStdString(base_tdb->description).trimmed()) {
                    return desc;
                }
            }
        }
        return tr("Официальный загружаемый контент (DLC). Включает дополнительные игровые материалы, бонусы или сценарии.");
    };

    struct RowItem {
        QString type;
        QString tid;
        QString name;
        QString desc;
        QString ver;
        QString internal_ver;
        QString status;
        int type_priority{0}; // 0 = Update, 1 = DLC, 2 = Mod
        u64 raw_tid{0};
    };
    std::vector<RowItem> rows;

    int total_dlcs = 0;
    int total_updates = 0;
    int total_mods = 0;

    QString update_ver_str;
    QString update_internal_ver_str = QStringLiteral("0");

    // 1. Try PatchManager control metadata
    if (const auto nacp = patch_manager.GetControlMetadata().first; nacp != nullptr) {
        const auto ver = nacp->GetVersionString();
        if (!ver.empty() && ver != "0") {
            update_ver_str = QString::fromStdString(ver);
        }
    }

    // 2. Try provider update version
    const u32 prov_update_num = provider.GetEntryVersion(FileSys::GetUpdateTitleID(title_id)).value_or(0);
    if (prov_update_num > 0) {
        update_internal_ver_str = QString::number(prov_update_num);
        if (update_ver_str.isEmpty() || update_ver_str == QStringLiteral("1.0.0") || update_ver_str == QStringLiteral("0")) {
            update_ver_str = QString::number(prov_update_num);
        }
    }

    // 3. Try reading NACP directly from the running file
    if ((update_ver_str.isEmpty() || update_ver_str == QStringLiteral("1.0.0") || update_ver_str == QStringLiteral("0")) && !m_current_addons_game_path.empty()) {
        const auto v_file = Core::GetGameFileFromPath(QtCommon::vfs, m_current_addons_game_path);
        if (v_file) {
            const auto file_loader = Loader::GetLoader(*QtCommon::system, v_file);
            if (file_loader) {
                FileSys::NACP file_nacp;
                if (file_loader->ReadControlData(file_nacp) == Loader::ResultStatus::Success) {
                    const auto ver = file_nacp.GetVersionString();
                    if (!ver.empty() && ver != "0") {
                        update_ver_str = QString::fromStdString(ver);
                    }
                }
            }
        }
    }

    // 4. Try matching version pair (e.g. "(1.0.7 - 393216 - ...") from filename
    if (!m_current_addons_game_path.empty()) {
        static const QRegularExpression fn_pair_ver_regex{QStringLiteral(R"(\(([0-9]+\.[0-9]+(?:\.[0-9]+)*)\s*-\s*([0-9]+))")};
        const auto fm = fn_pair_ver_regex.match(QString::fromStdString(m_current_addons_game_path));
        if (fm.hasMatch() && !fm.captured(1).isEmpty()) {
            if (fm.captured(1) != QStringLiteral("1.0.0") || update_ver_str.isEmpty() || update_ver_str == QStringLiteral("0")) {
                update_ver_str = fm.captured(1);
            }

            update_internal_ver_str = fm.captured(2);

            const u32 f_int = update_internal_ver_str.toUInt();
            if ((update_ver_str.isEmpty() || update_ver_str == QStringLiteral("1.0.0")) && f_int > 0 && (f_int % 65536U) == 0 && (f_int / 65536U) <= 200) {
                update_ver_str = QStringLiteral("1.0.%1").arg(f_int / 65536U);
            }
        } else {
            static const QRegularExpression fn_ver_regex{QStringLiteral(R"((?:[\(\[\s]v?|\b)([0-9]+\.[0-9]+(?:\.[0-9]+)*)(?!\s*(?:GB|MB|KB|TB|ГБ|МБ|КБ|Б|B)\b))")};
            const auto m = fn_ver_regex.match(QString::fromStdString(m_current_addons_game_path));
            if (m.hasMatch() && m.hasCaptured(1) && (update_ver_str.isEmpty() || update_ver_str == QStringLiteral("1.0.0"))) {
                update_ver_str = m.captured(1);
            }
            static const QRegularExpression fn_vnum_regex{QStringLiteral(R"(\[v([0-9]+)\])")};
            const auto vm = fn_vnum_regex.match(QString::fromStdString(m_current_addons_game_path));
            if (vm.hasMatch() && update_internal_ver_str == QStringLiteral("0")) {
                update_internal_ver_str = vm.captured(1);
            }
        }
    }

    while (update_ver_str.startsWith(QLatin1Char('v'), Qt::CaseInsensitive)) {
        update_ver_str.remove(0, 1);
    }
    update_ver_str = update_ver_str.trimmed();

    if (update_ver_str.isEmpty() || update_ver_str == QStringLiteral("0")) {
        update_ver_str = QStringLiteral("1.0.0");
    }

    // 1. Collect individual DLCs from ContentProvider
    const auto aoc_data = provider.ListEntriesFilter(
        FileSys::TitleType::AOC, FileSys::ContentRecordType::Data);
    std::set<u64> seen_dlc_ids;
    std::set<u64> seen_update_ids;

    for (const auto& entry : aoc_data) {
        if (FileSys::GetBaseTitleID(entry.title_id) == FileSys::GetBaseTitleID(title_id) ||
            (entry.title_id >= title_id + 1 && entry.title_id < title_id + 0x2000)) {
            seen_dlc_ids.insert(entry.title_id);
            total_dlcs++;

            QString nacp_title;
            const auto dlc_ctrl = provider.GetEntry(entry.title_id, FileSys::ContentRecordType::Control);
            if (dlc_ctrl) {
                const auto [nacp, icon] = patch_manager.ParseControlNCA(*dlc_ctrl);
                if (nacp) {
                    nacp_title = QString::fromStdString(nacp->GetApplicationName());
                }
            }

            const QString dlc_name = resolve_dlc_name(entry.title_id, total_dlcs, nacp_title);
            const QString dlc_desc = resolve_dlc_desc(entry.title_id, total_dlcs);
            const u32 dlc_ver = provider.GetEntryVersion(entry.title_id).value_or(0);

            rows.push_back({
                tr("DLC"),
                QString::fromStdString(fmt::format("{:016X}", entry.title_id)),
                dlc_name,
                dlc_desc,
                QStringLiteral("1.0.0"),
                QString::number(dlc_ver),
                tr("✓ В файле / Активно"),
                1,
                entry.title_id,
            });
        }
    }

    // 2. Fallback for DLCs listed in PatchManager if not separately indexed in provider
    for (const auto& p : patches) {
        if (p.type == FileSys::PatchType::DLC) {
            const QStringList dlc_indices = QString::fromStdString(p.version).split(QLatin1Char(','), Qt::SkipEmptyParts);
            for (const auto& idx_str : dlc_indices) {
                const u32 idx_val = idx_str.trimmed().toUInt();
                const u64 generated_tid = (title_id & 0xFFFFFFFFFFFFF000) | (idx_val > 0 ? (0x1000 | (idx_val & 0x7FF)) : 0x1001);
                if (seen_dlc_ids.find(generated_tid) == seen_dlc_ids.end()) {
                    seen_dlc_ids.insert(generated_tid);
                    total_dlcs++;

                    const QString dlc_name = resolve_dlc_name(generated_tid, total_dlcs);
                    const QString dlc_desc = resolve_dlc_desc(generated_tid, total_dlcs);

                    rows.push_back({
                        tr("DLC"),
                        QString::fromStdString(fmt::format("{:016X}", generated_tid)),
                        dlc_name,
                        dlc_desc,
                        QStringLiteral("1.0.0"),
                        QStringLiteral("0"),
                        tr("✓ В файле / Активно"),
                        1,
                        generated_tid,
                    });
                }
            }
        } else if (p.type == FileSys::PatchType::Update) {
            seen_update_ids.insert(p.title_id);
            total_updates++;
            u32 update_num = provider.GetEntryVersion(FileSys::GetUpdateTitleID(title_id)).value_or(0);
            if (update_num == 0 && update_internal_ver_str != QStringLiteral("0")) {
                update_num = update_internal_ver_str.toUInt();
            }
            const QString upd_name = tr("Пакет обновления игры");
            const QString upd_desc = tr("Накопительный пакет обновлений. Включает оптимизацию производительности, исправления ошибок и актуальные игровые данные.");

            rows.push_back({
                tr("Update"),
                QString::fromStdString(fmt::format("{:016X}", p.title_id)),
                upd_name,
                upd_desc,
                update_ver_str,
                update_num > 0 ? QString::number(update_num) : update_internal_ver_str,
                p.enabled ? tr("✓ В файле / Активно") : tr("Отключено"),
                0,
                p.title_id,
            });
        } else if (p.type == FileSys::PatchType::Mod) {
            const std::string lower_name = Common::ToLower(p.name);
            if (lower_name == "sdmc" || lower_name == "romfs" ||
                lower_name.find("sdmc") != std::string::npos ||
                lower_name.find("romfs") != std::string::npos) {
                continue;
            }
            total_mods++;
            rows.push_back({
                tr("Mod"),
                QString::fromStdString(fmt::format("{:016X}", p.title_id)),
                QString::fromStdString(p.name),
                tr("Пользовательская модификация игры (LayeredFS)"),
                QStringLiteral("-"),
                QStringLiteral("-"),
                p.enabled ? tr("✓ Установлен") : tr("Отключен"),
                2,
                p.title_id,
            });
        }
    }

    // 3. Fallback scan for DLCs and Updates directly inside the running file / container if not registered in provider
    if (!m_current_addons_game_path.empty()) {
        const auto game_vfs = Core::GetGameFileFromPath(QtCommon::vfs, m_current_addons_game_path);
        if (game_vfs) {
            const auto nsp = std::make_shared<FileSys::NSP>(game_vfs);
            if (nsp && nsp->GetStatus() == Loader::ResultStatus::Success) {
                for (const auto& [nca_tid, nca_map] : nsp->GetNCAs()) {
                    // Embedded Update NCA check (ends in 0x800)
                    if ((nca_tid & 0x800) != 0 && (nca_tid & 0xFFFFFFFFFFFFF000) == (title_id & 0xFFFFFFFFFFFFF000)) {
                        if (seen_update_ids.find(nca_tid) == seen_update_ids.end()) {
                            seen_update_ids.insert(nca_tid);
                            total_updates++;

                            const QString upd_name = tr("Пакет обновления игры");
                            const QString upd_desc = tr("Накопительный пакет обновлений, вшитый в файл игры. Включает исправления и игровые ресурсы.");

                            rows.push_back({
                                tr("Update"),
                                QString::fromStdString(fmt::format("{:016X}", nca_tid)),
                                upd_name,
                                upd_desc,
                                update_ver_str,
                                update_internal_ver_str,
                                tr("✓ В файле / Активно"),
                                0,
                                nca_tid,
                            });
                        }
                    }
                    // Embedded DLC NCA check
                    else if (((nca_tid & 0xFFFFFFFFFFFFF000) == (title_id & 0xFFFFFFFFFFFFF000) ||
                         (nca_tid >= title_id + 1 && nca_tid < title_id + 0x2000)) &&
                        nca_tid != title_id) {
                        if (seen_dlc_ids.find(nca_tid) == seen_dlc_ids.end()) {
                            seen_dlc_ids.insert(nca_tid);
                            total_dlcs++;

                            const QString dlc_name = resolve_dlc_name(nca_tid, total_dlcs);
                            const QString dlc_desc = resolve_dlc_desc(nca_tid, total_dlcs);

                            rows.push_back({
                                tr("DLC"),
                                QString::fromStdString(fmt::format("{:016X}", nca_tid)),
                                dlc_name,
                                dlc_desc,
                                QStringLiteral("1.0.0"),
                                QStringLiteral("0"),
                                tr("✓ В файле / Активно"),
                                1,
                                nca_tid,
                            });
                        }
                    }
                }
            }
        }

        // Check filename tag +1U or (1G+1U)
        static const QRegularExpression fn_u_tag{QStringLiteral(R"((?:\+|\b)([0-9]+)U(?:\b|\)))"), QRegularExpression::CaseInsensitiveOption};
        const auto um = fn_u_tag.match(QString::fromStdString(m_current_addons_game_path));
        if (um.hasMatch() && seen_update_ids.empty()) {
            const u64 upd_tid = FileSys::GetUpdateTitleID(title_id);
            seen_update_ids.insert(upd_tid);
            total_updates++;

            const QString upd_name = tr("Пакет обновления игры");
            const QString upd_desc = tr("Накопительный пакет обновлений, вшитый в файл игры. Включает исправления и игровые ресурсы.");

            rows.push_back({
                tr("Update"),
                QString::fromStdString(fmt::format("{:016X}", upd_tid)),
                upd_name,
                upd_desc,
                update_ver_str,
                update_internal_ver_str,
                tr("✓ В файле / Активно"),
                0,
                upd_tid,
            });
        }

        // Check filename tags like +1D, +2D, (1G+1U+1D), (1G+3D)
        static const QRegularExpression fn_dlc_tag{QStringLiteral(R"((?:\+|\b)([0-9]+)D(?:LC)?(?:\b|\)))"), QRegularExpression::CaseInsensitiveOption};
        const auto dm = fn_dlc_tag.match(QString::fromStdString(m_current_addons_game_path));
        if (dm.hasMatch() && dm.hasCaptured(1)) {
            const int tag_count = dm.captured(1).toInt();
            for (int i = 1; i <= tag_count; ++i) {
                const u64 generated_tid = (title_id & 0xFFFFFFFFFFFFF000) | (0x1000 + i);
                if (seen_dlc_ids.find(generated_tid) == seen_dlc_ids.end()) {
                    seen_dlc_ids.insert(generated_tid);
                    total_dlcs++;

                    const QString dlc_name = resolve_dlc_name(generated_tid, i);
                    const QString dlc_desc = resolve_dlc_desc(generated_tid, i);

                    rows.push_back({
                        tr("DLC"),
                        QString::fromStdString(fmt::format("{:016X}", generated_tid)),
                        dlc_name,
                        dlc_desc,
                        QStringLiteral("1.0.0"),
                        QStringLiteral("0"),
                        tr("✓ В файле / Активно"),
                        1,
                        generated_tid,
                    });
                }
            }
        }
    }

    // 4. Add missing DLCs from TitleDB / Tinfoil that are not present in the game file
    for (size_t i = 0; i < tdb_dlcs.size(); ++i) {
        const auto& dlc_entry = tdb_dlcs[i];
        u64 dlc_tid = 0;
        try {
            dlc_tid = std::stoull(dlc_entry.id, nullptr, 16);
        } catch (const std::exception& e) {
            LOG_DEBUG(Frontend, "Invalid DLC title ID '{}', synthesizing fallback index {}: {}",
                      dlc_entry.id, i + 1, e.what());
            dlc_tid = (title_id & 0xFFFFFFFFFFFFF000) | (0x1000 + i + 1);
        }

        if (seen_dlc_ids.find(dlc_tid) == seen_dlc_ids.end()) {
            QString name_str = QString::fromStdString(dlc_entry.name).trimmed();
            QString cleaned = clean_item_name(name_str);
            if (cleaned.isEmpty()) cleaned = name_str;
            if (cleaned.isEmpty()) cleaned = tr("Дополнение #%1").arg(i + 1);

            QString desc_str = QString::fromStdString(dlc_entry.description).trimmed();
            if (desc_str.isEmpty() || (base_tdb.has_value() && desc_str == QString::fromStdString(base_tdb->description).trimmed())) {
                desc_str = tr("Официальный загружаемый контент (DLC). Отсутствует в файлах игры.");
            }

            rows.push_back({
                tr("DLC"),
                QString::fromStdString(fmt::format("{:016X}", dlc_tid)),
                cleaned,
                desc_str,
                QStringLiteral("-"),
                QStringLiteral("-"),
                tr("Отсутствует"),
                1,
                dlc_tid,
            });
        }
    }

    auto format_dlc_count_ru = [](int count) -> QString {
        const int mod10 = count % 10;
        const int mod100 = count % 100;
        if (mod100 >= 11 && mod100 <= 19) {
            return tr("%1 дополнений").arg(count);
        }
        if (mod10 == 1) {
            return tr("%1 дополнение").arg(count);
        }
        if (mod10 >= 2 && mod10 <= 4) {
            return tr("%1 дополнения").arg(count);
        }
        return tr("%1 дополнений").arg(count);
    };

    const int tinfoil_dlc_count = TitleDB::TitleDatabase::Instance().GetDlcCount(title_id);
    const QString tinfoil_badge_text = tinfoil_dlc_count > 0 ? format_dlc_count_ru(tinfoil_dlc_count) : (base_tdb.has_value() ? tr("0 дополнений") : tr("Не найдено"));

    auto* header_card = new QWidget(&dlg);
    header_card->setStyleSheet(QStringLiteral("background-color: %1; border: 1px solid %2; border-radius: 8px; padding: 6px;").arg(pal.card, pal.border));
    auto* header_layout = new QVBoxLayout(header_card);
    header_layout->setContentsMargins(14, 10, 14, 10);
    header_layout->setSpacing(6);

    auto* title_label = new QLabel(tr("<h2 style='margin:0; color:%1;'>%2</h2>").arg(pal.accent, full_display_name), header_card);
    const QString dlc_bg = pal.is_light ? QStringLiteral("#DCFCE7") : QStringLiteral("#143324");
    const QString dlc_fg = pal.is_light ? QStringLiteral("#166534") : QStringLiteral("#00E676");
    const QString ver_bg = pal.is_light ? QStringLiteral("#FEF3C7") : QStringLiteral("#2D2915");
    const QString ver_fg = pal.is_light ? QStringLiteral("#92400E") : QStringLiteral("#FFCA28");
    const QString mod_bg = pal.is_light ? QStringLiteral("#F3E8FF") : QStringLiteral("#2E183A");
    const QString mod_fg = pal.is_light ? QStringLiteral("#6B21A8") : QStringLiteral("#E040FB");
    auto* badges_label = new QLabel(tr(
        "<span style='background:%1; color:%2; padding:4px 9px; border-radius:5px; font-weight:bold;'>ID: %3</span> &nbsp; "
        "<span style='background:%4; color:%5; padding:4px 9px; border-radius:5px; font-weight:bold;'>Дополнений в файле: %6</span> &nbsp; "
        "<span style='background:%1; color:%7; padding:4px 9px; border-radius:5px; font-weight:bold;'>Всего в базе Tinfoil: %8</span> &nbsp; "
        "<span style='background:%9; color:%10; padding:4px 9px; border-radius:5px; font-weight:bold;'>Версия игры: %11</span> &nbsp; "
        "<span style='background:%12; color:%13; padding:4px 9px; border-radius:5px; font-weight:bold;'>Модов: %14</span>")
        .arg(pal.cardAlt, pal.textPrimary, tid_str, dlc_bg, dlc_fg, QString::number(total_dlcs))
        .arg(pal.accent, tinfoil_badge_text, ver_bg, ver_fg, update_ver_str, mod_bg, mod_fg, QString::number(total_mods)), header_card);

    header_layout->addWidget(title_label);
    header_layout->addWidget(badges_label);
    main_layout->addWidget(header_card);

    auto* search_box = new QLineEdit(&dlg);
    search_box->setPlaceholderText(StormLang(
        QStringLiteral("Поиск по названию, описанию или Title ID..."),
        QStringLiteral("Search by title, description, or Title ID..."),
        QStringLiteral("Suche nach Titel, Beschreibung oder Title-ID..."),
        QStringLiteral("Rechercher par titre, description ou Title ID..."),
        QStringLiteral("按名称、描述或 Title ID 搜索..."),
        QStringLiteral("タイトル、説明、または Title ID で検索...")
    ));
    search_box->setClearButtonEnabled(true);
    main_layout->addWidget(search_box);

    auto* table = new QTableWidget(&dlg);
    table->setColumnCount(8);
    table->setHorizontalHeaderLabels({
        StormLangStorm11(QStringLiteral("№"), QStringLiteral("#"), QStringLiteral("Nr."), QStringLiteral("N°"), QStringLiteral("序号"), QStringLiteral("번호"), QStringLiteral("番号"), QStringLiteral("N.º"), QStringLiteral("N."), QStringLiteral("N.º"), QStringLiteral("क्र.")),
        StormLangStorm11(QStringLiteral("Тип"), QStringLiteral("Type"), QStringLiteral("Typ"), QStringLiteral("Type"), QStringLiteral("类型"), QStringLiteral("유형"), QStringLiteral("タイプ"), QStringLiteral("Tipo"), QStringLiteral("Tipo"), QStringLiteral("Tipo"), QStringLiteral("प्रकार")),
        StormLangStorm11(QStringLiteral("Title ID"), QStringLiteral("Title ID"), QStringLiteral("Titel-ID"), QStringLiteral("ID de titre"), QStringLiteral("Title ID"), QStringLiteral("타이틀 ID"), QStringLiteral("タイトル ID"), QStringLiteral("ID de título"), QStringLiteral("ID titolo"), QStringLiteral("ID do título"), QStringLiteral("शीर्षक आईडी")),
        StormLangStorm11(QStringLiteral("Полное название"), QStringLiteral("Full Name"), QStringLiteral("Vollständiger Name"), QStringLiteral("Nom complet"), QStringLiteral("完整名称"), QStringLiteral("전체 이름"), QStringLiteral("完全な名前"), QStringLiteral("Nombre completo"), QStringLiteral("Nome completo"), QStringLiteral("Nome completo"), QStringLiteral("पूरा नाम")),
        StormLangStorm11(QStringLiteral("Описание"), QStringLiteral("Description"), QStringLiteral("Beschreibung"), QStringLiteral("Description"), QStringLiteral("描述"), QStringLiteral("설명"), QStringLiteral("説明"), QStringLiteral("Descripción"), QStringLiteral("Descrizione"), QStringLiteral("Descrição"), QStringLiteral("विवरण")),
        StormLangStorm11(QStringLiteral("Версия"), QStringLiteral("Version"), QStringLiteral("Version"), QStringLiteral("Version"), QStringLiteral("版本"), QStringLiteral("버전"), QStringLiteral("バージョン"), QStringLiteral("Versión"), QStringLiteral("Versione"), QStringLiteral("Versão"), QStringLiteral("संस्करण")),
        StormLangStorm11(QStringLiteral("Внутренняя версия"), QStringLiteral("Internal Version"), QStringLiteral("Interne Version"), QStringLiteral("Version interne"), QStringLiteral("内部版本"), QStringLiteral("내부 버전"), QStringLiteral("内部バージョン"), QStringLiteral("Versión interna"), QStringLiteral("Versione interna"), QStringLiteral("Versão interna"), QStringLiteral("आंतरिक संस्करण")),
        StormLangStorm11(QStringLiteral("Статус"), QStringLiteral("Status"), QStringLiteral("Status"), QStringLiteral("Statut"), QStringLiteral("状态"), QStringLiteral("상태"), QStringLiteral("ステータス"), QStringLiteral("Estado"), QStringLiteral("Stato"), QStringLiteral("Status"), QStringLiteral("स्थिति"))
    });
    table->setWordWrap(true);
    table->setTextElideMode(Qt::ElideNone);
    table->setSelectionBehavior(QAbstractItemView::SelectItems);
    table->setSelectionMode(QAbstractItemView::ExtendedSelection);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setContextMenuPolicy(Qt::CustomContextMenu);

    table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Interactive);
    table->setColumnWidth(3, 400);
    table->horizontalHeader()->setSectionResizeMode(4, QHeaderView::Stretch);
    table->horizontalHeader()->setSectionResizeMode(5, QHeaderView::Interactive);
    table->setColumnWidth(5, 95);
    table->horizontalHeader()->setSectionResizeMode(6, QHeaderView::Interactive);
    table->setColumnWidth(6, 140);
    table->horizontalHeader()->setSectionResizeMode(7, QHeaderView::ResizeToContents);
    table->verticalHeader()->setVisible(false);
    table->verticalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    main_layout->addWidget(table);

    int row_idx = 0;
    QStringList copy_lines;
    copy_lines << QStringLiteral("============================================================");
    copy_lines << tr("STORM SWITCH - Список дополнений и обновлений");
    copy_lines << tr("Игра: %1 (ID: %2)").arg(full_display_name, tid_str);
    copy_lines << tr("Версия игры: %1 | Дополнений в файле: %2 | В базе Tinfoil: %3 | Модов: %4")
        .arg(update_ver_str, QString::number(total_dlcs), QString::number(tinfoil_dlc_count), QString::number(total_mods));
    copy_lines << QStringLiteral("------------------------------------------------------------");

    // Sort rows: Updates (0) -> DLCs (1, sorted by raw_tid) -> Mods (2, sorted by name)
    std::stable_sort(rows.begin(), rows.end(), [](const RowItem& a, const RowItem& b) {
        if (a.type_priority != b.type_priority) {
            return a.type_priority < b.type_priority;
        }
        if (a.type_priority == 1) {
            return a.raw_tid < b.raw_tid;
        }
        if (a.type_priority == 2) {
            return a.name < b.name;
        }
        return a.raw_tid < b.raw_tid;
    });

    for (const auto& r : rows) {
        table->insertRow(row_idx);

        auto* item0 = new QTableWidgetItem();
        item0->setData(Qt::EditRole, row_idx + 1);
        item0->setTextAlignment(Qt::AlignCenter);
        table->setItem(row_idx, 0, item0);

        auto* item1 = new QTableWidgetItem(r.type);
        item1->setTextAlignment(Qt::AlignCenter);
        if (r.type == tr("Update")) {
            item1->setForeground(QColor(pal.is_light ? QStringLiteral("#B45309") : QStringLiteral("#FFCA28")));
        } else if (r.type == tr("DLC")) {
            item1->setForeground(QColor(pal.accent));
        } else if (r.type == tr("Mod")) {
            item1->setForeground(QColor(pal.accentHover));
        }
        table->setItem(row_idx, 1, item1);

        auto* item2 = new QTableWidgetItem(r.tid);
        item2->setTextAlignment(Qt::AlignCenter);
        table->setItem(row_idx, 2, item2);

        auto* item3 = new QTableWidgetItem(r.name);
        table->setItem(row_idx, 3, item3);

        auto* item4 = new QTableWidgetItem(r.desc);
        table->setItem(row_idx, 4, item4);

        auto* item5 = new QTableWidgetItem(r.ver);
        item5->setTextAlignment(Qt::AlignCenter);
        table->setItem(row_idx, 5, item5);

        auto* item6 = new QTableWidgetItem(r.internal_ver);
        item6->setTextAlignment(Qt::AlignCenter);
        table->setItem(row_idx, 6, item6);

        auto* item7 = new QTableWidgetItem(r.status);
        item7->setTextAlignment(Qt::AlignCenter);
        if (r.status == tr("Отсутствует")) {
            item7->setText(tr("Отсутствует"));
            item7->setForeground(QColor(pal.is_light ? QStringLiteral("#B91C1C") : QStringLiteral("#EF4444")));
            const QColor muted_fg(pal.textSecondary);
            item3->setForeground(muted_fg);
            item0->setForeground(muted_fg);
            item1->setForeground(muted_fg);
            item2->setForeground(muted_fg);
            item4->setForeground(muted_fg);
            item5->setForeground(muted_fg);
            item6->setForeground(muted_fg);
        } else if (r.status.contains(QStringLiteral("✓"))) {
            item7->setForeground(QColor(pal.is_light ? QStringLiteral("#047857") : QStringLiteral("#00E676")));
            QFont f = item7->font();
            f.setBold(true);
            item7->setFont(f);
        }
        table->setItem(row_idx, 7, item7);

        copy_lines << tr("%1. [%2] %3 - %4 | %5 | Версия: %6 (Внутр: %7) | %8")
            .arg(QString::number(row_idx + 1), r.type, r.tid, r.name, r.desc, r.ver, r.internal_ver, r.status);
        row_idx++;
    }

    if (row_idx == 0) {
        table->insertRow(0);
        for (int c = 0; c < 8; ++c) {
            table->setItem(0, c, new QTableWidgetItem(c == 3 ? tr("Дополнения или обновления не обнаружены.") : QStringLiteral("-")));
        }
        copy_lines << tr("Дополнения не найдены.");
    } else {
        copy_lines << QStringLiteral("============================================================");
        copy_lines << tr("Всего элементов: %1").arg(row_idx);
    }

    table->setSortingEnabled(true);

    connect(search_box, &QLineEdit::textChanged, [table](const QString& text) {
        for (int r = 0; r < table->rowCount(); ++r) {
            bool match = false;
            for (int c = 0; c < table->columnCount(); ++c) {
                auto* item = table->item(r, c);
                if (item && item->text().contains(text, Qt::CaseInsensitive)) {
                    match = true;
                    break;
                }
            }
            table->setRowHidden(r, !match);
        }
    });

    // Custom Context Menu for individual field copy
    connect(table, &QTableWidget::customContextMenuRequested, [table](const QPoint& pos) {
        QTableWidgetItem* item = table->itemAt(pos);
        if (!item) return;
        QMenu menu(table);
        menu.addAction(StormLang(QStringLiteral("Копировать ячейку"), QStringLiteral("Copy Cell")), [item] {
            QGuiApplication::clipboard()->setText(item->text());
        });
        const int row = item->row();
        auto* tid_item = table->item(row, 2);
        if (tid_item) {
            menu.addAction(StormLang(QStringLiteral("Копировать Title ID"), QStringLiteral("Copy Title ID")), [tid_item] {
                QGuiApplication::clipboard()->setText(tid_item->text());
            });
        }
        auto* name_item = table->item(row, 3);
        if (name_item) {
            menu.addAction(StormLang(QStringLiteral("Копировать название"), QStringLiteral("Copy Name")), [name_item] {
                QGuiApplication::clipboard()->setText(name_item->text());
            });
        }
        auto* desc_item = table->item(row, 4);
        if (desc_item) {
            menu.addAction(StormLang(QStringLiteral("Копировать описание"), QStringLiteral("Copy Description")), [desc_item] {
                QGuiApplication::clipboard()->setText(desc_item->text());
            });
        }
        menu.addSeparator();
        menu.addAction(StormLang(QStringLiteral("Копировать строку целиком"), QStringLiteral("Copy Entire Row")), [table, row] {
            QStringList cell_texts;
            for (int col = 0; col < table->columnCount(); ++col) {
                auto* cell = table->item(row, col);
                if (cell) cell_texts << cell->text();
            }
            QGuiApplication::clipboard()->setText(cell_texts.join(QStringLiteral(" | ")));
        });
        menu.exec(table->viewport()->mapToGlobal(pos));
    });

    // Ctrl+C Shortcut for cell selection
    auto* copy_shortcut = new QShortcut(QKeySequence::Copy, table);
    connect(copy_shortcut, &QShortcut::activated, [table] {
        const auto selected_items = table->selectedItems();
        if (selected_items.isEmpty()) return;
        if (selected_items.size() == 1) {
            QGuiApplication::clipboard()->setText(selected_items.first()->text());
            return;
        }
        QMap<int, QMap<int, QString>> row_col_map;
        for (auto* item : selected_items) {
            row_col_map[item->row()][item->column()] = item->text();
        }
        QStringList rows_str;
        for (auto row_it = row_col_map.begin(); row_it != row_col_map.end(); ++row_it) {
            QStringList cols_str;
            for (auto col_it = row_it.value().begin(); col_it != row_it.value().end(); ++col_it) {
                cols_str << col_it.value();
            }
            rows_str << cols_str.join(QLatin1Char('\t'));
        }
        QGuiApplication::clipboard()->setText(rows_str.join(QLatin1Char('\n')));
    });

    main_layout->addWidget(table);

    auto* btn_layout = new QHBoxLayout();
    auto* copy_btn = new QPushButton(StormLang(
        QStringLiteral("Копировать список"),
        QStringLiteral("Copy List"),
        QStringLiteral("Liste kopieren"),
        QStringLiteral("Copier la liste"),
        QStringLiteral("复制列表"),
        QStringLiteral("リストをコピー")
    ), &dlg);
    copy_btn->setObjectName(QStringLiteral("CopyBtn"));
    connect(copy_btn, &QPushButton::clicked, [copy_lines, copy_btn] {
        QGuiApplication::clipboard()->setText(copy_lines.join(QLatin1Char('\n')));
        copy_btn->setText(StormLang(
            QStringLiteral("Скопировано в буфер обмена!"),
            QStringLiteral("Copied to clipboard!"),
            QStringLiteral("In Zwischenablage kopiert!"),
            QStringLiteral("Copié dans le presse-papiers !"),
            QStringLiteral("已复制到剪贴板！"),
            QStringLiteral("クリップボードにコピーしました！")
        ));
        QTimer::singleShot(2000, copy_btn, [copy_btn] {
            copy_btn->setText(StormLang(
                QStringLiteral("Копировать список"),
                QStringLiteral("Copy List"),
                QStringLiteral("Liste kopieren"),
                QStringLiteral("Copier la liste"),
                QStringLiteral("复制列表"),
                QStringLiteral("リストをコピー")
            ));
        });
    });

    auto* manage_btn = new QPushButton(StormLang(
        QStringLiteral("Управление дополнениями..."),
        QStringLiteral("Manage Add-ons..."),
        QStringLiteral("Add-ons verwalten..."),
        QStringLiteral("Gérer les extensions..."),
        QStringLiteral("管理附加组件..."),
        QStringLiteral("アドオンを管理...")
    ), &dlg);
    connect(manage_btn, &QPushButton::clicked, [this, title_id, &dlg] {
        dlg.accept();
        OpenPerGameConfiguration(title_id, m_current_addons_game_path);
    });

    auto* close_btn = new QPushButton(StormLang(
        QStringLiteral("Закрыть"),
        QStringLiteral("Close"),
        QStringLiteral("Schließen"),
        QStringLiteral("Fermer"),
        QStringLiteral("关闭"),
        QStringLiteral("閉じる")
    ), &dlg);
    connect(close_btn, &QPushButton::clicked, &dlg, &QDialog::accept);

    btn_layout->addWidget(copy_btn);
    btn_layout->addWidget(manage_btn);
    btn_layout->addStretch();
    btn_layout->addWidget(close_btn);

    main_layout->addLayout(btn_layout);

    dlg.exec();
}
