// SPDX-FileCopyrightText: Copyright 2025 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <memory>
#include <QScrollArea>

class QCheckBox;
class QSpinBox;

namespace Core {
class System;
}

namespace Ui {
class ConfigureDebug;
}

class ConfigureDebug : public QScrollArea {
    Q_OBJECT

public:
    explicit ConfigureDebug(const Core::System& system_, QWidget* parent = nullptr);
    ~ConfigureDebug() override;

    void ApplyConfiguration();
    void SetConfiguration();

private:
    void changeEvent(QEvent* event) override;

    void RetranslateUI();

    std::unique_ptr<Ui::ConfigureDebug> ui;
    QCheckBox* storm_tier2_rewrite_checkbox{};

    const Core::System& system;

    bool crash_dump_warning_shown{false};
};
