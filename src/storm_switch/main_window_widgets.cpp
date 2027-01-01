// SPDX-FileCopyrightText: Copyright 2026 STORM TEAM
// SPDX-License-Identifier: GPL-3.0-or-later

// Z-17: MainWindow widget initialization and grouped status bar layout.
// Status bar quick-toggle buttons and volume popup live in main_window_widgets_statusbar.cpp.

#include "storm_switch/main_window_internal.h"
#include "storm_switch/common/storm_icons.h"
#include <QScreen>
#include <QThreadPool>
#include <QToolButton>

namespace {

void PurgeLegacyAutoFixIniAsync() {
    const auto config_dir = Common::FS::GetEdenPath(Common::FS::EdenPath::ConfigDir);
    const auto stamp_path = config_dir / "storm_legacy_ini_migrated.stamp";
    std::error_code stamp_ec;
    if (std::filesystem::exists(stamp_path, stamp_ec)) {
        return;
    }

    QThreadPool::globalInstance()->start([config_dir, stamp_path]() {
        try {
            const auto custom_config_path = config_dir / "custom";
            std::error_code ec;
            if (std::filesystem::exists(custom_config_path, ec)) {
                for (const auto& entry :
                     std::filesystem::directory_iterator(custom_config_path, ec)) {
                    if (ec) {
                        break;
                    }
                    if (entry.is_regular_file(ec) && entry.path().extension() == ".ini") {
                        std::ifstream f(entry.path(), std::ios::binary);
                        if (!f.is_open()) {
                            continue;
                        }
                        std::string content((std::istreambuf_iterator<char>(f)),
                                            std::istreambuf_iterator<char>());
                        f.close();
                        if (content.find("storm_fix_applied") != std::string::npos ||
                            content.find("storm_fix_dont_ask") != std::string::npos) {
                            std::filesystem::remove(entry.path(), ec);
                        }
                    }
                }
            }
            std::filesystem::create_directories(config_dir, ec);
            std::ofstream stamp(stamp_path, std::ios::trunc);
            if (stamp.is_open()) {
                stamp << "1\n";
            }
        } catch (const std::exception& e) {
            LOG_WARNING(Frontend,
                        "Failed while pruning stale temporary widget cache files: {}",
                        e.what());
        }
    });
}

QLabel* CreateTelemetryLabel(const QString& tooltip, const QString& object_name = {},
                             bool capsule = true) {
    auto* label = new QLabel();
    if (!object_name.isEmpty()) {
        label->setObjectName(object_name);
    }
    label->setToolTip(tooltip);
    if (capsule) {
        label->setProperty("stormStatusCapsule", true);
    }
    return label;
}

} // namespace

void MainWindow::InitializeWidgets() {
    render_window = new GRenderWindow(this, input_subsystem);
    render_window->hide();

    game_list = new GameList(QtCommon::vfs, QtCommon::provider.get(), *play_time_manager,
                             *QtCommon::system, this);
    ui->horizontalLayout->addWidget(game_list);

    game_list_placeholder = new GameListPlaceholder(this);
    ui->horizontalLayout->addWidget(game_list_placeholder);
    game_list_placeholder->setVisible(false);

    loading_screen = new LoadingScreen(ui->centralwidget);
    loading_screen->hide();
    connect(loading_screen, &LoadingScreen::Hidden, this, [this] {
        loading_screen->Clear();
        if (emulation_running && render_window) {
            render_window->show();
            render_window->setFocus();
        }
    });

    multiplayer_state = new MultiplayerState(this, game_list->GetModel(), ui->action_Leave_Room,
                                             ui->action_Show_Room, *QtCommon::system);
    multiplayer_state->setVisible(false);

    // Create status bar
    message_label = new QLabel();
    // Configured separately for left alignment
    message_label->setFrameStyle(QFrame::NoFrame);
    message_label->setContentsMargins(4, 0, 4, 0);
    message_label->setAlignment(Qt::AlignLeft);
    statusBar()->addPermanentWidget(message_label, 1);

    shader_building_label = CreateTelemetryLabel(
        StormLangStorm11(
            QStringLiteral("Количество компилируемых шейдеров"),
            QStringLiteral("The amount of shaders currently being built"),
            QStringLiteral("Anzahl der aktuell erstellten Shader"),
            QStringLiteral("Nombre de shaders en cours de compilation"),
            QStringLiteral("当前正在编译的着色器数量"),
            QStringLiteral("현재 빌드 중인 셰이더 수"),
            QStringLiteral("現在ビルド中のシェーダーの数"),
            QStringLiteral("Cantidad de sombreadores en compilación"),
            QStringLiteral("Quantità di shader in compilazione"),
            QStringLiteral("Quantidade de shaders sendo compilados"),
            QStringLiteral("वर्तमान में बनाए जा रहे शेडर्स की संख्या")),
        QStringLiteral("ShaderBuildingLabel"), false);
    shader_building_label->setProperty("compiling", false);

    res_scale_label = CreateTelemetryLabel(
        StormLangStorm11(
            QStringLiteral("Текущий множитель масштабирования разрешения экрана"),
            QStringLiteral("The current selected resolution scaling multiplier"),
            QStringLiteral("Aktueller Auflösungsskalierungs-Multiplikator"),
            QStringLiteral("Multiplicateur de mise à l'échelle de résolution actuel"),
            QStringLiteral("当前选择的分辨率缩放倍率"),
            QStringLiteral("현재 선택된 해상도 배율"),
            QStringLiteral("現在の解像度スケーリング倍率"),
            QStringLiteral("Multiplicador de escala de resolución actual"),
            QStringLiteral("Moltiplicatore di scala della risoluzione attuale"),
            QStringLiteral("Multiplicador de escala de resolução atual"),
            QStringLiteral("वर्तमान संकल्प स्केलिंग गुणक")),
        {}, false);

    emu_speed_label = CreateTelemetryLabel(
        StormLangStorm11(
            QStringLiteral("Текущая скорость эмуляции. Значения выше или ниже 100% означают ускорение или замедление работы относительно Switch."),
            QStringLiteral("Current emulation speed. Values higher or lower than 100% indicate emulation is running faster or slower than a Switch."),
            QStringLiteral("Aktuelle Emulationsgeschwindigkeit. Werte über oder unter 100 % bedeuten schnellere oder langsamere Ausführung."),
            QStringLiteral("Vitesse d'émulation actuelle. Les valeurs supérieures ou inférieures à 100 % indiquent une vitesse plus ou moins rapide qu'une Switch."),
            QStringLiteral("当前模拟速度。高于或低于 100% 表示模拟速度快于或慢于真实 Switch。"),
            QStringLiteral("현재 에뮬레이션 속도. 100% 이상 또는 이하는 Switch보다 빠르거나 느림을 나타냅니다."),
            QStringLiteral("現在のエミュレーション速度。100%より上または下の場合は実機より速いまたは遅いことを示します。"),
            QStringLiteral("Velocidad de emulación actual. Valores superiores o inferiores al 100% indican emulación más rápida o lenta que una Switch."),
            QStringLiteral("Velocità di emulazione attuale. Valori superiori o inferiori al 100% indicano un'emulazione più veloce o più lenta di una Switch."),
            QStringLiteral("Velocidade de emulação atual. Valores acima ou abaixo de 100% indicam emulação mais rápida ou lenta que um Switch."),
            QStringLiteral("वर्तमान अनुकरण गति। 100% से अधिक या कम मान Switch से तेज़ या धीमे चलने का संकेत देते हैं।")),
        QStringLiteral("EmuSpeedLabel"));

    game_fps_label = CreateTelemetryLabel(
        StormLangStorm11(
            QStringLiteral("Частота кадров в секунду (FPS), отображаемая игрой в данный момент."),
            QStringLiteral("How many frames per second the game is currently displaying."),
            QStringLiteral("Aktuelle Bildwiederholrate (FPS) des Spiels."),
            QStringLiteral("Nombre d'images par seconde (FPS) actuellement affichées par le jeu."),
            QStringLiteral("游戏当前显示的每秒帧数 (FPS)。"),
            QStringLiteral("게임이 현재 표시 중인 초당 프레임 수 (FPS)."),
            QStringLiteral("ゲームが現在表示している1秒あたりのフレーム数（FPS）。"),
            QStringLiteral("Fotogramas por segundo (FPS) que muestra el juego actualmente."),
            QStringLiteral("Fotogrammi al secondo (FPS) attualmente visualizzati dal gioco."),
            QStringLiteral("Quadros por segundo (FPS) exibidos atualmente pelo jogo."),
            QStringLiteral("गेम वर्तमान में प्रति सेकंड कितने फ्रेम (FPS) प्रदर्शित कर रहा है।")),
        QStringLiteral("GameFpsLabel"));

    emu_frametime_label = CreateTelemetryLabel(
        StormLangStorm11(
            QStringLiteral("Время формирования кадра эмуляции (Frame Time) в миллисекундах. Для плавных 60 FPS время должно составлять не более 16,67 мс."),
            QStringLiteral("Time taken to emulate a Switch frame in milliseconds. For 60 FPS full-speed emulation this should be at most 16.67 ms."),
            QStringLiteral("Frame-Zeit in Millisekunden. Für flüssige 60 FPS sollte dies maximal 16,67 ms betragen."),
            QStringLiteral("Temps d'émulation d'une image en millisecondes. Pour 60 FPS, cela doit être au maximum de 16,67 ms."),
            QStringLiteral("模拟一帧所需的时间（毫秒）。要达到流畅的 60 FPS，该数值应不高于 16.67 毫秒。"),
            QStringLiteral("Switch 프레임을 에뮬레이트하는 데 걸리는 시간(밀리초). 원활한 60 FPS 에뮬레이션을 위해서는 최대 16.67ms여야 합니다."),
            QStringLiteral("Switchフレームの処理時間（ミリ秒）。滑らかな60 FPSでは最大16.67ミリ秒である必要があります。"),
            QStringLiteral("Tiempo necesario para emular un fotograma de Switch en milisegundos. Para 60 FPS fluidos debe ser como máximo de 16.67 ms."),
            QStringLiteral("Tempo impiegato per emulare un frame Switch in millisecondi. Per 60 FPS fluidi dovrebbe essere al massimo 16,67 ms."),
            QStringLiteral("Tempo necessário para emular um quadro do Switch em milissegundos. Para 60 FPS suaves, deve ser no máximo 16,67 ms."),
            QStringLiteral("मिलीसेकंड में एक Switch फ़्रेम का अनुकरण करने में लगा समय। 60 FPS के लिए यह अधिकतम 16.67 ms होना चाहिए।")),
        QStringLiteral("EmuFrametimeLabel"));

    emu_ram_label = CreateTelemetryLabel(
        StormLangStorm11(
            QStringLiteral("Реально используемая оперативная память: процесс эмулятора (Working Set) и общее потребление ОЗУ системы."),
            QStringLiteral("Actual RAM usage in real time: emulator process Working Set and total system RAM usage."),
            QStringLiteral("Tatsächliche RAM-Auslastung in Echtzeit: Emulator-Prozess und gesamter Systemspeicher."),
            QStringLiteral("Mémoire vive réellement utilisée : processus de l'émulateur et mémoire totale du système."),
            QStringLiteral("实时实际内存占用：模拟器进程工作集与系统总内存使用量。"),
            QStringLiteral("실시간 실제 RAM 사용량: 에뮬레이터 프로세스 및 전체 시스템 메모리 사용량."),
            QStringLiteral("実際のリアルタイムメモリ使用量：エミュレータプロセスとシステム全体のRAM使用量。"),
            QStringLiteral("Uso real de memoria RAM en tiempo real: proceso del emulador y memoria total del sistema."),
            QStringLiteral("Utilizzo reale della RAM in tempo reale: processo dell'emulatore e memoria di sistema totale."),
            QStringLiteral("Uso real de memória RAM em tempo real: processo do emulador e memória total do sistema."),
            QStringLiteral("वास्तविक समय में वास्तविक RAM उपयोग: एमुलेटर प्रक्रिया और कुल सिस्टम मेमोरी।")),
        QStringLiteral("EmuRamLabel"));

    for (auto* label : {shader_building_label, res_scale_label, emu_speed_label, game_fps_label,
                        emu_frametime_label, emu_ram_label}) {
        label->setVisible(false);
        label->setFrameStyle(QFrame::NoFrame);
        label->setContentsMargins(4, 0, 4, 0);
        statusBar()->addPermanentWidget(label);
    }

    // M-09: Purge legacy auto-fix configuration files once in background, gated by stamp file.
    PurgeLegacyAutoFixIniAsync();

    firmware_label = new QPushButton();
    firmware_label->setObjectName(QStringLiteral("FirmwareButton"));
    firmware_label->setVisible(false);
    firmware_label->setFocusPolicy(Qt::NoFocus);
    firmware_label->setCursor(Qt::PointingHandCursor);
    firmware_label->setIcon(StormIcons::Get(StormIcons::IconId::Firmware, 15));
    connect(firmware_label, &QPushButton::clicked, this, &MainWindow::ShowFirmwareContextMenu);
    firmware_label->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(firmware_label, &QPushButton::customContextMenuRequested, this,
            [this](const QPoint&) { ShowFirmwareContextMenu(); });

    tas_label = new QLabel();
    tas_label->setObjectName(QStringLiteral("TASlabel"));
    tas_label->setFocusPolicy(Qt::NoFocus);
    tas_label->setVisible(false);
    statusBar()->insertPermanentWidget(0, tas_label);

    InitializeStatusBarControls();
    InitializeStatusBarGroups();
}

void MainWindow::InitializeStatusBarGroups() {
    m_status_groups.clear();
    m_status_group_headers.clear();

    auto createGroup = [this](int group_index, const QString& title, const QString& group_key,
                              const QList<QWidget*>& widgets) -> QWidget* {
        static constexpr std::array<StormIcons::IconId, 8> kSectionIcons = {
            StormIcons::IconId::SecControls, StormIcons::IconId::SecAddons,
            StormIcons::IconId::SecRender,   StormIcons::IconId::SecGraphics,
            StormIcons::IconId::SecAstc,     StormIcons::IconId::SecMode,
            StormIcons::IconId::SecSystem,   StormIcons::IconId::SecNetwork,
        };
        auto* container = new QWidget();
        container->setObjectName(QStringLiteral("StatusBarGroup"));
        container->setAttribute(Qt::WA_StyledBackground, true);
        container->setProperty("stormStatusCapsule", true);
        container->setMinimumHeight(38);
        container->setProperty("stormGroupIdx", group_index);
        container->setProperty("stormGroup", group_key);

        auto* layout = new QHBoxLayout(container);
        layout->setContentsMargins(6, 4, 6, 4);
        layout->setSpacing(6);
        layout->setAlignment(Qt::AlignVCenter);

        auto* headerBtn = new QToolButton();
        headerBtn->setToolButtonStyle(Qt::ToolButtonIconOnly);
        headerBtn->setFixedSize(28, 28);
        headerBtn->setIconSize(QSize(18, 18));
        if (group_index >= 0 && group_index < static_cast<int>(kSectionIcons.size())) {
            headerBtn->setIcon(
                StormIcons::Get(kSectionIcons[static_cast<size_t>(group_index)], 18));
        }
        headerBtn->setObjectName(QStringLiteral("StatusBarGroupLabel"));
        headerBtn->setProperty("stormSectionIcon", true);
        headerBtn->setAutoRaise(true);
        headerBtn->setCursor(Qt::PointingHandCursor);
        headerBtn->setFocusPolicy(Qt::NoFocus);
        headerBtn->setToolTip(StormLang(
            QStringLiteral("Нажмите для быстрого меню раздела «%1»").arg(title),
            QStringLiteral("Click for quick menu of \"%1\" section").arg(title),
            QStringLiteral("Klicken für Schnellmenü des Abschnitts \"%1\"").arg(title),
            QStringLiteral("Cliquer pour le menu rapide de la section \"%1\"").arg(title),
            QStringLiteral("点击打开“%1”分区的快捷菜单").arg(title),
            QStringLiteral("クリックして「%1」セクションのクイックメニューを開く").arg(title)));
        auto show_grp = [this, group_index, container]() {
            ShowGroupMenu(group_index, container);
        };
        connect(headerBtn, &QToolButton::clicked, show_grp);
        headerBtn->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(headerBtn, &QToolButton::customContextMenuRequested, show_grp);
        layout->addWidget(headerBtn);

        auto* btnRow = new QWidget();
        btnRow->setObjectName(QStringLiteral("StatusBarBtnRow"));
        auto* btnLayout = new QHBoxLayout(btnRow);
        btnLayout->setContentsMargins(0, 1, 0, 1);
        btnLayout->setSpacing(6);
        btnLayout->setAlignment(Qt::AlignVCenter);
        for (auto* w : widgets) {
            w->setMinimumHeight(26);
            if (auto* btn = qobject_cast<QPushButton*>(w)) {
                btn->setProperty("stormStatusPill", true);
                btn->setProperty("stormGroup", group_key);
                btn->setIconSize(QSize(16, 16));
            }
            btnLayout->addWidget(w);
        }
        layout->addWidget(btnRow);

        container->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(container, &QWidget::customContextMenuRequested, show_grp);

        m_status_groups.push_back(container);
        return container;
    };

    // --- Group 0: Controls ---
    statusBar()->insertPermanentWidget(
        0, createGroup(
               0,
               StormLangStorm11(
                   QStringLiteral("Управление"), QStringLiteral("Controls"),
                   QStringLiteral("Steuerung"), QStringLiteral("Commandes"),
                   QStringLiteral("控制"), QStringLiteral("컨트롤"), QStringLiteral("操作"),
                   QStringLiteral("Controles"), QStringLiteral("Controlli"),
                   QStringLiteral("Controles"), QStringLiteral("नियंत्रण")),
               QStringLiteral("controls"), {refresh_button, fullscreen_button}));

    // --- Group 1: Add-ons ---
    statusBar()->insertPermanentWidget(
        1, createGroup(
               1,
               StormLangStorm11(
                   QStringLiteral("Дополнения"), QStringLiteral("Add-ons"),
                   QStringLiteral("Add-ons"), QStringLiteral("Extensions"),
                   QStringLiteral("附加组件"), QStringLiteral("추가 콘텐츠"),
                   QStringLiteral("アドオン"), QStringLiteral("Complementos"),
                   QStringLiteral("Componenti aggiuntivi"), QStringLiteral("Complementos"),
                   QStringLiteral("अतिरिक्त सामग्री")),
               QStringLiteral("addons"), {addons_status_button, gamefix_status_button}));

    // --- Group 2: Render ---
    statusBar()->insertPermanentWidget(
        2, createGroup(
               2,
               StormLangStorm11(
                   QStringLiteral("Рендер"), QStringLiteral("Render"),
                   QStringLiteral("Render"), QStringLiteral("Rendu"), QStringLiteral("渲染"),
                   QStringLiteral("렌더"), QStringLiteral("レンダー"), QStringLiteral("Render"),
                   QStringLiteral("Render"), QStringLiteral("Render"), QStringLiteral("रेंडर")),
               QStringLiteral("render"),
               {renderer_status_button, gpu_accuracy_button, cpu_accuracy_button,
                vsync_mode_button, dma_accuracy_button, gpu_fence_button, nvdec_status_button}));

    // --- Group 3: Graphics ---
    statusBar()->insertPermanentWidget(
        3, createGroup(
               3,
               StormLangStorm11(
                   QStringLiteral("Графика"), QStringLiteral("Graphics"),
                   QStringLiteral("Grafik"), QStringLiteral("Graphismes"), QStringLiteral("图形"),
                   QStringLiteral("그래픽"), QStringLiteral("グラフィックス"),
                   QStringLiteral("Gráficos"), QStringLiteral("Grafica"),
                   QStringLiteral("Gráficos"), QStringLiteral("ग्राफ़िक्स")),
               QStringLiteral("graphics"),
               {aa_status_button, filter_status_button, shader_status_button, aspect_ratio_button,
                res_scale_button, vram_mode_button, anisotropy_button, disk_cache_button}));

    // --- Group 4: ASTC ---
    statusBar()->insertPermanentWidget(
        4, createGroup(4, QStringLiteral("ASTC"), QStringLiteral("astc"),
                       {astc_decode_button, astc_recompress_button}));

    // --- Group 5: Mode ---
    statusBar()->insertPermanentWidget(
        5, createGroup(
               5,
               StormLangStorm11(
                   QStringLiteral("Режим"), QStringLiteral("Mode"), QStringLiteral("Modus"),
                   QStringLiteral("Mode"), QStringLiteral("模式"), QStringLiteral("모드"),
                   QStringLiteral("モード"), QStringLiteral("Modo"), QStringLiteral("Modo"),
                   QStringLiteral("Modo"), QStringLiteral("मोड")),
               QStringLiteral("mode"),
               {dock_status_button, airplane_mode_button, speed_limit_button, volume_button,
                mute_button}));

    // --- Group 6: System ---
    auto* sys_group = createGroup(
        6,
        StormLangStorm11(
            QStringLiteral("Система"), QStringLiteral("System"), QStringLiteral("System"),
            QStringLiteral("Système"), QStringLiteral("系统"), QStringLiteral("시스템"),
            QStringLiteral("システム"), QStringLiteral("Sistema"), QStringLiteral("Sistema"),
            QStringLiteral("Sistema"), QStringLiteral("सिस्टम")),
        QStringLiteral("system"), {firmware_label});
    statusBar()->insertPermanentWidget(6, sys_group);

    // --- Group 7: Network ---
    auto* net_group = createGroup(
        7,
        StormLangStorm11(
            QStringLiteral("Сеть"), QStringLiteral("Network"), QStringLiteral("Netzwerk"),
            QStringLiteral("Réseau"), QStringLiteral("网络"), QStringLiteral("네트워크"),
            QStringLiteral("ネットワーク"), QStringLiteral("Red"), QStringLiteral("Rete"),
            QStringLiteral("Rede"), QStringLiteral("नेटवर्क")),
        QStringLiteral("network"), {multiplayer_state->GetStatusButton()});
    statusBar()->insertPermanentWidget(7, net_group);

    statusBar()->insertPermanentWidget(8, footer_customize_button);
    statusBar()->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(statusBar(), &QStatusBar::customContextMenuRequested, this,
            &MainWindow::ShowFooterCustomizeMenu);

    LoadFooterSettings();
    UpdateStatusButtons();

    statusBar()->setContentsMargins(6, 4, 6, 4);
    statusBar()->setMinimumHeight(50);
    statusBar()->setVisible(true);
}
