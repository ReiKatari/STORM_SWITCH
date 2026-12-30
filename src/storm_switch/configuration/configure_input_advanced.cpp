// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2020 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <QColorDialog>
#include <QComboBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
#include "common/settings.h"
#include "core/core.h"
#include "hid_core/frontend/emulated_controller.h"
#include "hid_core/hid_core.h"
#include "qt_common/qt_compat.h"
#include "ui_configure_input_advanced.h"
#include "storm_switch/configuration/configure_input_advanced.h"
#include "qt_common/config/uisettings.h"

#include "storm_switch/common/storm_lang.h"
#include "storm_switch/common/storm_theme.h"

ConfigureInputAdvanced::ConfigureInputAdvanced(Core::HID::HIDCore& hid_core_, QWidget* parent)
    : QWidget(parent), ui(std::make_unique<Ui::ConfigureInputAdvanced>()), hid_core{hid_core_} {
    ui->setupUi(this);

    controllers_color_buttons = {{
        {
            ui->player1_left_body_button,
            ui->player1_left_buttons_button,
            ui->player1_right_body_button,
            ui->player1_right_buttons_button,
        },
        {
            ui->player2_left_body_button,
            ui->player2_left_buttons_button,
            ui->player2_right_body_button,
            ui->player2_right_buttons_button,
        },
        {
            ui->player3_left_body_button,
            ui->player3_left_buttons_button,
            ui->player3_right_body_button,
            ui->player3_right_buttons_button,
        },
        {
            ui->player4_left_body_button,
            ui->player4_left_buttons_button,
            ui->player4_right_body_button,
            ui->player4_right_buttons_button,
        },
        {
            ui->player5_left_body_button,
            ui->player5_left_buttons_button,
            ui->player5_right_body_button,
            ui->player5_right_buttons_button,
        },
        {
            ui->player6_left_body_button,
            ui->player6_left_buttons_button,
            ui->player6_right_body_button,
            ui->player6_right_buttons_button,
        },
        {
            ui->player7_left_body_button,
            ui->player7_left_buttons_button,
            ui->player7_right_body_button,
            ui->player7_right_buttons_button,
        },
        {
            ui->player8_left_body_button,
            ui->player8_left_buttons_button,
            ui->player8_right_body_button,
            ui->player8_right_buttons_button,
        },
    }};

    for (std::size_t player_idx = 0; player_idx < controllers_color_buttons.size(); ++player_idx) {
        auto& color_buttons = controllers_color_buttons[player_idx];
        for (std::size_t button_idx = 0; button_idx < color_buttons.size(); ++button_idx) {
            connect(color_buttons[button_idx], &QPushButton::clicked, this,
                    [this, player_idx, button_idx] {
                        OnControllerButtonClick(player_idx, button_idx);
                    });
        }
    }

    mouse_mode_label = new QLabel(this);
    combo_mouse_mode = new QComboBox(this);
    combo_mouse_mode->setObjectName(QStringLiteral("combo_mouse_mode"));
    for (int i = 0; i < 5; ++i) {
        combo_mouse_mode->addItem(QString());
    }
    mouse_panning_configure = new QPushButton(this);
    mouse_panning_configure->setObjectName(QStringLiteral("mouse_panning_configure"));

    if (auto* grid = qobject_cast<QGridLayout*>(ui->emulatedDevicesGroupBox->layout())) {
        // P0-22: Hide duplicate mouse_enabled checkbox; combo_mouse_mode is the single source of truth
        ui->mouse_enabled->setVisible(false);
        grid->removeWidget(ui->mouse_enabled);
        auto* mouse_row_widget = new QWidget(ui->emulatedDevicesGroupBox);
        auto* mouse_row = new QHBoxLayout(mouse_row_widget);
        mouse_row->setContentsMargins(0, 0, 0, 0);
        mouse_row->setSpacing(8);
        mouse_mode_label->setProperty("hvFieldLabel", true);
        mouse_row->addWidget(mouse_mode_label);
        mouse_row->addWidget(combo_mouse_mode, 1);
        grid->addWidget(mouse_row_widget, 1, 0, 1, 2);
        grid->addWidget(mouse_panning_configure, 1, 2);
    }

    connect(combo_mouse_mode, qOverload<int>(&QComboBox::currentIndexChanged), this,
            [this](int idx) {
                const QSignalBlocker blocker(ui->mouse_enabled);
                ui->mouse_enabled->setChecked(idx != 0);
                UpdateUIEnabled();
            });
    connect(mouse_panning_configure, &QPushButton::clicked, this,
            [this] { CallMouseConfigDialog(); });
    RetranslateUI();
    connect(ui->debug_enabled, &QCheckBox::STATE_CHANGED, this,
            &ConfigureInputAdvanced::UpdateUIEnabled);
    connect(ui->touchscreen_enabled, &QCheckBox::STATE_CHANGED, this,
            &ConfigureInputAdvanced::UpdateUIEnabled);
    connect(ui->enable_ring_controller, &QCheckBox::STATE_CHANGED, this,
            &ConfigureInputAdvanced::UpdateUIEnabled);

    connect(ui->debug_configure, &QPushButton::clicked, this,
            [this] { CallDebugControllerDialog(); });
    connect(ui->touchscreen_advanced, &QPushButton::clicked, this,
            [this] { CallTouchscreenConfigDialog(); });
    connect(ui->buttonMotionTouch, &QPushButton::clicked, this,
            [this] { CallMotionTouchConfigDialog(); });
    connect(ui->ring_controller_configure, &QPushButton::clicked, this,
            [this] { CallRingControllerDialog(); });
    connect(ui->camera_configure, &QPushButton::clicked, this, [this] { CallCameraDialog(); });

#ifndef _WIN32
    ui->enable_raw_input->setVisible(false);
    ui->disable_wgi_xinput->setVisible(false);
#endif

    LoadConfiguration();
}

ConfigureInputAdvanced::~ConfigureInputAdvanced() = default;

void ConfigureInputAdvanced::OnControllerButtonClick(std::size_t player_idx,
                                                     std::size_t button_idx) {
    const QColor new_bg_color = QColorDialog::getColor(controllers_colors[player_idx][button_idx]);
    if (!new_bg_color.isValid()) {
        return;
    }
    controllers_colors[player_idx][button_idx] = new_bg_color;
    const auto pal = StormTheme::GetThemePalette();
    controllers_color_buttons[player_idx][button_idx]->setStyleSheet(
        QStringLiteral("QPushButton { background-color: %1; border: 1.5px solid %2; border-radius: 6px; min-width: 60px; min-height: 26px; }"
                       "QPushButton:hover { border: 1.5px solid %3; }")
            .arg(controllers_colors[player_idx][button_idx].name(), pal.border, pal.accent));
}

void ConfigureInputAdvanced::ApplyConfiguration() {
    for (std::size_t player_idx = 0; player_idx < controllers_color_buttons.size(); ++player_idx) {
        auto& player = Settings::values.players.GetValue()[player_idx];
        std::array<u32, 4> colors{};
        std::transform(controllers_colors[player_idx].begin(), controllers_colors[player_idx].end(),
                       colors.begin(), [](QColor color) { return color.rgb(); });

        player.body_color_left = colors[0];
        player.button_color_left = colors[1];
        player.body_color_right = colors[2];
        player.button_color_right = colors[3];

        hid_core.GetEmulatedControllerByIndex(player_idx)->ReloadColorsFromSettings();
    }

    Settings::values.debug_pad_enabled = ui->debug_enabled->isChecked();
    const int mode_idx = combo_mouse_mode ? combo_mouse_mode->currentIndex() : 0;
    if (mode_idx == 0) {
        Settings::values.mouse_enabled.SetValue(false);
        Settings::values.mouse_panning.SetValue(false);
        Settings::values.mouse_mode.SetValue(Settings::MouseMode::Off);
    } else if (mode_idx == 1) {
        Settings::values.mouse_enabled.SetValue(true);
        Settings::values.mouse_panning.SetValue(true);
        Settings::values.mouse_mode.SetValue(Settings::MouseMode::MousePanning);
    } else if (mode_idx == 2) {
        Settings::values.mouse_enabled.SetValue(true);
        Settings::values.mouse_panning.SetValue(false);
        Settings::values.mouse_mode.SetValue(Settings::MouseMode::HidMouse);
    } else if (mode_idx == 3) {
        Settings::values.mouse_enabled.SetValue(true);
        Settings::values.mouse_panning.SetValue(false);
        Settings::values.mouse_mode.SetValue(Settings::MouseMode::JoyCon2Mouse);
    } else {
        Settings::values.mouse_enabled.SetValue(true);
        Settings::values.mouse_panning.SetValue(false);
        Settings::values.mouse_mode.SetValue(Settings::MouseMode::TouchVirtualCursor);
    }
    Settings::values.keyboard_enabled = ui->keyboard_enabled->isChecked();
    Settings::values.emulate_analog_keyboard = ui->emulate_analog_keyboard->isChecked();
    Settings::values.touchscreen.enabled = ui->touchscreen_enabled->isChecked();
    Settings::values.enable_raw_input = ui->enable_raw_input->isChecked();
    Settings::values.disable_wgi_xinput = ui->disable_wgi_xinput->isChecked();
    Settings::values.enable_udp_controller = ui->enable_udp_controller->isChecked();
    Settings::values.controller_navigation = ui->controller_navigation->isChecked();
    Settings::values.enable_ring_controller = ui->enable_ring_controller->isChecked();
    Settings::values.enable_ir_sensor = ui->enable_ir_sensor->isChecked();
    Settings::values.enable_joycon_driver = ui->enable_joycon_driver->isChecked();
    Settings::values.enable_procon_driver = ui->enable_procon_driver->isChecked();
    Settings::values.random_amiibo_id = ui->random_amiibo_id->isChecked();
}

void ConfigureInputAdvanced::LoadConfiguration() {
    for (std::size_t player_idx = 0; player_idx < controllers_color_buttons.size(); ++player_idx) {
        auto& player = Settings::values.players.GetValue()[player_idx];
        std::array<u32, 4> colors = {
            player.body_color_left,
            player.button_color_left,
            player.body_color_right,
            player.button_color_right,
        };

        std::transform(colors.begin(), colors.end(), controllers_colors[player_idx].begin(),
                       [](u32 rgb) { return QColor::fromRgb(rgb); });

        const auto pal = StormTheme::GetThemePalette();
        for (std::size_t button_idx = 0; button_idx < colors.size(); ++button_idx) {
            controllers_color_buttons[player_idx][button_idx]->setStyleSheet(
                QStringLiteral("QPushButton { background-color: %1; border: 1.5px solid %2; border-radius: 6px; min-width: 60px; min-height: 26px; }"
                               "QPushButton:hover { border: 1.5px solid %3; }")
                    .arg(controllers_colors[player_idx][button_idx].name(), pal.border, pal.accent));
        }
    }

    ui->debug_enabled->setChecked(Settings::values.debug_pad_enabled.GetValue());
    const auto cur_mode = Settings::values.mouse_mode.GetValue();
    const bool cur_pan = Settings::values.mouse_panning.GetValue();
    const bool cur_enabled = Settings::values.mouse_enabled.GetValue();
    int mode_idx = 0;
    if (cur_mode == Settings::MouseMode::MousePanning) {
        mode_idx = 1;
    } else if (cur_mode == Settings::MouseMode::HidMouse) {
        mode_idx = 2;
    } else if (cur_mode == Settings::MouseMode::JoyCon2Mouse) {
        mode_idx = 3;
    } else if (cur_mode == Settings::MouseMode::TouchVirtualCursor) {
        mode_idx = 4;
    } else if (cur_pan) {
        mode_idx = 1;
    } else if (cur_enabled) {
        mode_idx = 2;
    }
    if (combo_mouse_mode) {
        const QSignalBlocker b1(combo_mouse_mode);
        combo_mouse_mode->setCurrentIndex(mode_idx);
    }
    {
        const QSignalBlocker b2(ui->mouse_enabled);
        ui->mouse_enabled->setChecked(mode_idx != 0);
    }
    ui->keyboard_enabled->setChecked(Settings::values.keyboard_enabled.GetValue());
    ui->emulate_analog_keyboard->setChecked(Settings::values.emulate_analog_keyboard.GetValue());
    ui->touchscreen_enabled->setChecked(Settings::values.touchscreen.enabled);
    ui->enable_raw_input->setChecked(Settings::values.enable_raw_input.GetValue());
    ui->disable_wgi_xinput->setChecked(Settings::values.disable_wgi_xinput.GetValue());
    ui->enable_udp_controller->setChecked(Settings::values.enable_udp_controller.GetValue());
    ui->controller_navigation->setChecked(Settings::values.controller_navigation.GetValue());
    ui->enable_ring_controller->setChecked(Settings::values.enable_ring_controller.GetValue());
    ui->enable_ir_sensor->setChecked(Settings::values.enable_ir_sensor.GetValue());
    ui->enable_joycon_driver->setChecked(Settings::values.enable_joycon_driver.GetValue());
    ui->enable_procon_driver->setChecked(Settings::values.enable_procon_driver.GetValue());
    ui->random_amiibo_id->setChecked(Settings::values.random_amiibo_id.GetValue());

    UpdateUIEnabled();
}

void ConfigureInputAdvanced::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) {
        RetranslateUI();
    }

    QWidget::changeEvent(event);
}

void ConfigureInputAdvanced::RetranslateUI() {
    ui->retranslateUi(this);
    ui->disable_wgi_xinput->setText(StormLang(
        QStringLiteral("Отключить SDL WGI/XInput (требуется перезапуск)"),
        QStringLiteral("Disable SDL WGI/XInput (restart required)"),
        QStringLiteral("SDL WGI/XInput deaktivieren (Neustart erforderlich)"),
        QStringLiteral("Désactiver SDL WGI/XInput (redémarrage requis)"),
        QStringLiteral("禁用 SDL WGI/XInput (需要重启)"),
        QStringLiteral("SDL WGI/XInput を無効化 (再起動が必要)")
    ));
    ui->disable_wgi_xinput->setToolTip(StormLang(
        QStringLiteral("Отключает драйверы контроллеров SDL WGI и XInput. Предотвращает конфликты курков, проблемы с вибрацией и ложные нажатия кнопки Home. Требуется перезапуск эмулятора."),
        QStringLiteral("Disables SDL WGI and XInput controller drivers. Prevents trigger conflicts, vibration issues, and synthetic Home button presses. Emulator restart required."),
        QStringLiteral("Deaktiviert SDL WGI- und XInput-Controller-Treiber. Verhindert Trigger-Konflikte, Vibrationsprobleme und falsche Home-Tastendrücke. Neustart des Emulators erforderlich."),
        QStringLiteral("Désactive les pilotes de manette SDL WGI et XInput. Évite les conflits de gâchettes, les problèmes de vibration et les appuis involontaires sur le bouton Home. Redémarrage de l'émulateur requis."),
        QStringLiteral("禁用 SDL WGI 和 XInput 控制器驱动程序。防止扳机冲突、震动问题和意外的 Home 键按下。需要重启模拟器。"),
        QStringLiteral("SDL WGI および XInput コントローラー ドライバーを無効化します。トリガーの競合、振動の問題、予期しない Home ボタンの押下を防ぎます。エミュレータの再起動が必要です。")
    ));
    ui->enable_raw_input->setText(StormLangStorm11(
        QStringLiteral("Прямой ввод мыши Raw Input (без ускорения)"),
        QStringLiteral("Enable Raw Input mouse capture (no acceleration)"),
        QStringLiteral("Raw-Input-Mauseingabe aktivieren (ohne Beschleunigung)"),
        QStringLiteral("Activer la capture souris Raw Input (sans accélération)"),
        QStringLiteral("启用 Raw Input 原始鼠标输入 (无加速)"),
        QStringLiteral("Raw Input 마우스 캡처 활성화 (가속 없음)"),
        QStringLiteral("Raw Input マウスキャプチャを有効化 (加速なし)"),
        QStringLiteral("Activar captura de ratón Raw Input (sin aceleración)"),
        QStringLiteral("Abilita acquisizione mouse Raw Input (senza accelerazione)"),
        QStringLiteral("Ativar captura de mouse Raw Input (sem aceleração)"),
        QStringLiteral("Raw Input माउस कैप्चर सक्षम करें (बिना त्वरण)")
    ));
    ui->enable_raw_input->setToolTip(StormLangStorm11(
        QStringLiteral("Использует низкоуровневый Win32 Raw Input (WM_INPUT) для плавного и точного вращения камеры мышью."),
        QStringLiteral("Uses low-level Win32 Raw Input (WM_INPUT) for smooth, accurate mouse camera control."),
        QStringLiteral("Nutzt Win32 Raw Input (WM_INPUT) für flüssige und präzise Mauskamerasteuerung."),
        QStringLiteral("Utilise Win32 Raw Input (WM_INPUT) pour une caméra souris fluide et précise."),
        QStringLiteral("使用底层 Win32 Raw Input (WM_INPUT) 实现平滑精准的鼠标视角控制。"),
        QStringLiteral("부드럽고 정확한 마우스 카메라 제어를 위해 Win32 Raw Input(WM_INPUT)을 사용합니다."),
        QStringLiteral("滑らかで正確なマウスカメラ操作のために Win32 Raw Input (WM_INPUT) を使用します。"),
        QStringLiteral("Usa Win32 Raw Input (WM_INPUT) para una cámara con ratón fluida y precisa."),
        QStringLiteral("Usa Win32 Raw Input (WM_INPUT) per una telecamera mouse fluida e precisa."),
        QStringLiteral("Usa Win32 Raw Input (WM_INPUT) para controle suave e preciso de câmera com mouse."),
        QStringLiteral("स्मूद और सटीक माउस कैमरा नियंत्रण के लिए Win32 Raw Input (WM_INPUT) उपयोग करता है।")
    ));
    if (mouse_mode_label) {
        mouse_mode_label->setText(StormLangStorm11(
            QStringLiteral("Мышь:"), QStringLiteral("Mouse:"), QStringLiteral("Maus:"),
            QStringLiteral("Souris :"), QStringLiteral("鼠标:"), QStringLiteral("마우스:"),
            QStringLiteral("マウス:"), QStringLiteral("Ratón:"), QStringLiteral("Mouse:"),
            QStringLiteral("Mouse:"), QStringLiteral("माउस:")));
    }
    if (combo_mouse_mode && combo_mouse_mode->count() >= 5) {
        combo_mouse_mode->setItemText(0, StormLangStorm11(
            QStringLiteral("Выключено"), QStringLiteral("Off"), QStringLiteral("Aus"),
            QStringLiteral("Désactivé"), QStringLiteral("关闭"), QStringLiteral("끄기"),
            QStringLiteral("オフ"), QStringLiteral("Desactivado"), QStringLiteral("Disattivato"),
            QStringLiteral("Desativado"), QStringLiteral("बंद")));
        combo_mouse_mode->setItemText(1, StormLangStorm11(
            QStringLiteral("Игровая камера (WASD + Мышь)"), QStringLiteral("Gameplay Camera (WASD + Mouse)"),
            QStringLiteral("Spielkamera (WASD + Maus)"), QStringLiteral("Caméra de jeu (WASD + Souris)"),
            QStringLiteral("游戏视角 (WASD + 鼠标)"), QStringLiteral("게임 카메라 (WASD + 마우스)"),
            QStringLiteral("ゲームカメラ (WASD + マウス)"), QStringLiteral("Cámara de juego (WASD + Ratón)"),
            QStringLiteral("Telecamera di gioco (WASD + Mouse)"), QStringLiteral("Câmera de jogo (WASD + Mouse)"),
            QStringLiteral("गेमप्ले कैमरा (WASD + माउस)")));
        combo_mouse_mode->setItemText(2, StormLangStorm11(
            QStringLiteral("USB HID мышь"), QStringLiteral("USB HID Mouse"),
            QStringLiteral("USB-HID-Maus"), QStringLiteral("Souris USB HID"),
            QStringLiteral("USB HID 鼠标"), QStringLiteral("USB HID 마우스"),
            QStringLiteral("USB HID マウス"), QStringLiteral("Ratón USB HID"),
            QStringLiteral("Mouse USB HID"), QStringLiteral("Mouse USB HID"),
            QStringLiteral("USB HID माउस")));
        combo_mouse_mode->setItemText(3, StormLangStorm11(
            QStringLiteral("Мышь Joy-Con 2"), QStringLiteral("Joy-Con 2 Mouse"),
            QStringLiteral("Joy-Con 2 Maus"), QStringLiteral("Souris Joy-Con 2"),
            QStringLiteral("Joy-Con 2 鼠标"), QStringLiteral("Joy-Con 2 마우스"),
            QStringLiteral("Joy-Con 2 マウス"), QStringLiteral("Ratón Joy-Con 2"),
            QStringLiteral("Mouse Joy-Con 2"), QStringLiteral("Mouse Joy-Con 2"),
            QStringLiteral("Joy-Con 2 माउस")));
        combo_mouse_mode->setItemText(4, StormLangStorm11(
            QStringLiteral("Виртуальный сенсорный курсор"), QStringLiteral("Touch Virtual Cursor"),
            QStringLiteral("Virtueller Touch-Cursor"), QStringLiteral("Curseur tactile virtuel"),
            QStringLiteral("虚拟触摸光标"), QStringLiteral("가상 터치 커서"),
            QStringLiteral("仮想タッチカーソル"), QStringLiteral("Cursor táctil virtual"),
            QStringLiteral("Cursore touch virtuale"), QStringLiteral("Cursor virtual de toque"),
            QStringLiteral("वर्चुअल टच कर्सर")));
    }
    if (mouse_panning_configure) {
        mouse_panning_configure->setText(StormLangStorm11(
            QStringLiteral("Настроить"), QStringLiteral("Configure"), QStringLiteral("Konfigurieren"),
            QStringLiteral("Configurer"), QStringLiteral("配置"), QStringLiteral("설정"),
            QStringLiteral("設定"), QStringLiteral("Configurar"), QStringLiteral("Configura"),
            QStringLiteral("Configurar"), QStringLiteral("कॉन्फ़िगर करें")));
    }
}

void ConfigureInputAdvanced::UpdateUIEnabled() {
    if (mouse_panning_configure && combo_mouse_mode) {
        mouse_panning_configure->setEnabled(combo_mouse_mode->currentIndex() == 1);
    }
    ui->debug_configure->setEnabled(ui->debug_enabled->isChecked());
    ui->touchscreen_advanced->setEnabled(ui->touchscreen_enabled->isChecked());
    ui->ring_controller_configure->setEnabled(ui->enable_ring_controller->isChecked());
#if !defined(YUZU_USE_QT_MULTIMEDIA)
    ui->enable_ir_sensor->setEnabled(false);
    ui->camera_configure->setEnabled(false);
#endif
}
