// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: 2022 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <memory>

#include <QWidget>

#include "qt_common/config/qt_config.h"
#include "ui_configure_input_per_game.h"
#include "storm_switch/configuration/input_profiles.h"

class QComboBox;
class QCheckBox;
class QLabel;

namespace Core {
class System;
} // namespace Core

class Config;

class ConfigureInputPerGame : public QWidget {
    Q_OBJECT

public:
    explicit ConfigureInputPerGame(Core::System& system_, QtConfig* config_,
                                   QWidget* parent = nullptr);

    /// Load and Save configurations to settings file.
    void ApplyConfiguration();

private:
    void changeEvent(QEvent* event) override;
    void RetranslateUI();

    /// Load configuration from settings file.
    void LoadConfiguration();

    /// Save configuration to settings file.
    void SaveConfiguration();

    std::unique_ptr<Ui::ConfigureInputPerGame> ui;
    std::unique_ptr<InputProfiles> profiles;

    std::array<QLabel*, 8> profile_labels;
    std::array<QComboBox*, 8> profile_comboboxes;

    QComboBox* quick_layout_combo{nullptr};
    QCheckBox* auto_switch_gamepad_chk{nullptr};

    Core::System& system;
    QtConfig* config;
};
