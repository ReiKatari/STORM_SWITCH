// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2019 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <QtConcurrent/QtConcurrent>
#include "common/settings.h"
#include "core/core.h"
#include "core/internal_network/network_interface.h"
#include "ui_configure_network.h"
#include "storm_switch/configuration/configure_network.h"

ConfigureNetwork::ConfigureNetwork(const Core::System& system_, QWidget* parent)
    : QWidget(parent), ui(std::make_unique<Ui::ConfigureNetwork>()), system{system_} {
    ui->setupUi(this);
    for (const auto& iface : Network::GetAvailableNetworkInterfaces())
        ui->network_interface->addItem(QString::fromStdString(iface.name));
    this->SetConfiguration();
}

ConfigureNetwork::~ConfigureNetwork() = default;

void ConfigureNetwork::ApplyConfiguration() {
    if (Settings::IsConfiguringGlobal()) {
        Settings::values.airplane_mode.SetGlobal(true);
        if (!system.IsPoweredOn()) {
            Settings::values.network_interface =
                ui->network_interface->currentText().toStdString();
        }
        Settings::values.airplane_mode = ui->airplane_mode->isChecked();
    } else {
        const bool checked = ui->airplane_mode->isChecked();
        const bool global_val = Settings::values.airplane_mode.GetValue(true);
        if (checked == global_val && Settings::values.airplane_mode.UsingGlobal()) {
            Settings::values.airplane_mode.SetGlobal(true);
        } else {
            Settings::values.airplane_mode.SetGlobal(false);
            Settings::values.airplane_mode.SetValue(checked);
        }
    }
}

void ConfigureNetwork::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) {
        RetranslateUI();
    }

    QWidget::changeEvent(event);
}

void ConfigureNetwork::RetranslateUI() {
    ui->retranslateUi(this);
}

void ConfigureNetwork::SetConfiguration() {
    const bool runtime_lock = !system.IsPoweredOn();
    auto const network_interface = Settings::values.network_interface.GetValue();
    auto const airplane_mode = Settings::values.airplane_mode.GetValue();
    const QString iface_qstr = QString::fromStdString(network_interface);
    if (!iface_qstr.isEmpty() && ui->network_interface->findText(iface_qstr) == -1) {
        ui->network_interface->addItem(iface_qstr);
    }
    ui->network_interface->setCurrentText(iface_qstr);
    ui->network_interface->setEnabled(runtime_lock && Settings::IsConfiguringGlobal());
    ui->airplane_mode->setChecked(airplane_mode);
}
