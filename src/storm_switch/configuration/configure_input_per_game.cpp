// SPDX-FileCopyrightText: 2022 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "common/settings.h"
#include "core/core.h"
#include "core/gamepad_preset_engine.h"
#include <QCheckBox>
#include <QHBoxLayout>
#include "frontend_common/config.h"
#include "hid_core/frontend/emulated_controller.h"
#include "hid_core/hid_core.h"
#include "ui_configure_input_per_game.h"
#include "storm_switch/configuration/configure_input_per_game.h"
#include "storm_switch/configuration/input_profiles.h"

ConfigureInputPerGame::ConfigureInputPerGame(Core::System& system_, QtConfig* config_,
                                             QWidget* parent)
    : QWidget(parent), ui(std::make_unique<Ui::ConfigureInputPerGame>()),
      profiles(std::make_unique<InputProfiles>()), system{system_}, config{config_} {
    ui->setupUi(this);
    profile_labels = {
        ui->label_player_1, ui->label_player_2, ui->label_player_3, ui->label_player_4,
        ui->label_player_5, ui->label_player_6, ui->label_player_7, ui->label_player_8,
    };
    profile_comboboxes = {
        ui->profile_player_1, ui->profile_player_2, ui->profile_player_3, ui->profile_player_4,
        ui->profile_player_5, ui->profile_player_6, ui->profile_player_7, ui->profile_player_8,
    };

    Settings::values.players.SetGlobal(false);

    const auto& profile_names = profiles->GetInputProfileNames();
    const auto populate_profiles = [this, &profile_names](size_t player_index) {
        const auto previous_profile =
            Settings::values.players.GetValue()[player_index].profile_name;

        auto* const player_combobox = profile_comboboxes[player_index];
        player_combobox->addItem(tr("Use global input configuration"));

        for (size_t index = 0; index < profile_names.size(); ++index) {
            const auto& profile_name = profile_names[index];
            player_combobox->addItem(QString::fromStdString(profile_name));
            if (profile_name == previous_profile) {
                // offset by 1 since the first element is the global config
                player_combobox->setCurrentIndex(static_cast<int>(index + 1));
            }
        }
    };
    for (size_t index = 0; index < profile_comboboxes.size(); ++index) {
        profile_labels[index]->setText(tr("Player %1 profile").arg(index + 1));
        populate_profiles(index);
    }

    if (auto* root_lay = layout()) {
        auto* quick_row = new QWidget(this);
        auto* hl = new QHBoxLayout(quick_row);
        hl->setContentsMargins(0, 6, 0, 2);
        hl->addWidget(new QLabel(tr("Quick input layout:"), quick_row));
        quick_layout_combo = new QComboBox(quick_row);
        quick_layout_combo->addItem(QStringLiteral("Gamepad"), static_cast<int>(Core::QuickInputLayout::Gamepad));
        quick_layout_combo->addItem(QStringLiteral("Keyboard + Mouse FPS"), static_cast<int>(Core::QuickInputLayout::KeyboardMouseFps));
        quick_layout_combo->addItem(QStringLiteral("Touch Overlay"), static_cast<int>(Core::QuickInputLayout::Touch));
        const u64 tid = Settings::GetCurrentProgramID();
        const int cur_layout = static_cast<int>(Core::GamepadPresetEngine::GetPerGameLayout(tid));
        quick_layout_combo->setCurrentIndex(cur_layout);
        connect(quick_layout_combo, &QComboBox::currentIndexChanged, this, [this](int idx) {
            const auto ql = static_cast<Core::QuickInputLayout>(quick_layout_combo->itemData(idx).toInt());
            Core::GamepadPresetEngine::SetPerGameLayout(Settings::GetCurrentProgramID(), ql);
            Core::GamepadPresetEngine::ApplyQuickInputLayout(ql, 0);
        });
        hl->addWidget(quick_layout_combo);
        auto_switch_gamepad_chk = new QCheckBox(tr("Auto-switch on gamepad connect"), quick_row);
        auto_switch_gamepad_chk->setChecked(Core::GamepadPresetEngine::GetAutoSwitchOnConnect());
        connect(auto_switch_gamepad_chk, &QCheckBox::toggled, this, [](bool on) {
            Core::GamepadPresetEngine::SetAutoSwitchOnConnect(on);
        });
        hl->addWidget(auto_switch_gamepad_chk);
        hl->addStretch(1);
        root_lay->addWidget(quick_row);
    }

    LoadConfiguration();
}

void ConfigureInputPerGame::ApplyConfiguration() {
    LoadConfiguration();
    SaveConfiguration();
}

void ConfigureInputPerGame::LoadConfiguration() {
    static constexpr size_t HANDHELD_INDEX = 8;

    auto& hid_core = system.HIDCore();
    bool all_global = true;
    Settings::values.players.SetGlobal(false);
    for (size_t player_index = 0; player_index < profile_comboboxes.size(); ++player_index) {
        auto* emulated_controller = hid_core.GetEmulatedControllerByIndex(player_index);
        auto* const player_combobox = profile_comboboxes[player_index];

        const auto selection_index = player_combobox->currentIndex();
        if (selection_index == 0) {
            Settings::values.players.GetValue()[player_index].profile_name = "";
            if (player_index == 0) {
                Settings::values.players.GetValue()[HANDHELD_INDEX] = {};
            }
            emulated_controller->ReloadFromSettings();
            continue;
        }
        const auto profile_name = player_combobox->itemText(selection_index).toStdString();
        if (profile_name.empty()) {
            continue;
        }
        all_global = false;
        auto& player = Settings::values.players.GetValue()[player_index];
        player.profile_name = profile_name;
        // Read from the profile into the custom player settings
        profiles->LoadProfile(profile_name, player_index);
        // Make sure the controller is connected
        player.connected = true;

        emulated_controller->ReloadFromSettings();

        if (player_index > 0) {
            continue;
        }
        // Handle Handheld cases
        auto& handheld_player = Settings::values.players.GetValue()[HANDHELD_INDEX];
        auto* handheld_controller = hid_core.GetEmulatedController(Core::HID::NpadIdType::Handheld);
        if (player.controller_type == Settings::ControllerType::Handheld) {
            handheld_player = player;
        } else {
            handheld_player = {};
        }
        handheld_controller->ReloadFromSettings();
    }
    Settings::values.players.SetGlobal(all_global);
}

void ConfigureInputPerGame::SaveConfiguration() {
    bool all_global = true;
    for (const auto* combobox : profile_comboboxes) {
        if (combobox->currentIndex() != 0) {
            all_global = false;
            break;
        }
    }
    Settings::values.players.SetGlobal(false);

    // Clear all controls from the config in case the user reverted back to globals
    config->ClearControlPlayerValues();
    if (!all_global) {
        for (size_t index = 0; index < Settings::values.players.GetValue().size(); ++index) {
            config->SaveQtControlPlayerValues(index);
        }
    }
    Settings::values.players.SetGlobal(all_global);
}

void ConfigureInputPerGame::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) {
        RetranslateUI();
    }

    QWidget::changeEvent(event);
}

void ConfigureInputPerGame::RetranslateUI() {
    ui->retranslateUi(this);
    for (size_t index = 0; index < profile_comboboxes.size(); ++index) {
        if (profile_labels[index]) {
            profile_labels[index]->setText(tr("Player %1 profile").arg(index + 1));
        }
        if (profile_comboboxes[index] && profile_comboboxes[index]->count() > 0) {
            profile_comboboxes[index]->setItemText(0, tr("Use global input configuration"));
        }
    }
}
