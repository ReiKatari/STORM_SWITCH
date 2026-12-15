// SPDX-FileCopyrightText: Copyright 2026 STORM TEAM
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2019 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <memory>
#include <vector>
#include <QWidget>
#include "core/internal_network/network_interface.h"

class QCheckBox;
class QComboBox;
class QGroupBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;

namespace Core {
class System;
}

namespace Ui {
class ConfigureNetwork;
}

class ConfigureNetwork : public QWidget {
    Q_OBJECT

public:
    explicit ConfigureNetwork(const Core::System& system_, QWidget* parent = nullptr);
    ~ConfigureNetwork() override;

    void ApplyConfiguration();

private:
    void BuildAdvancedCards();
    void RefreshInterfacesAndStatus(bool force_probe = false);
    void ApplyInterfaceList(const std::vector<Network::NetworkInterface>& ifaces);
    void UpdateSelectedInterfaceStatus();
    void SyncDnsPresetFields();
    void SyncProxyFields();
    void RunDiagnosticsProbe();
    void changeEvent(QEvent*) override;
    void RetranslateUI();
    void SetConfiguration();

    std::unique_ptr<Ui::ConfigureNetwork> ui;

    const Core::System& system;

    QLabel* m_mode_lbl{nullptr};
    QComboBox* m_network_mode{nullptr};
    QPushButton* m_refresh_iface_btn{nullptr};
    QLabel* m_iface_status_lbl{nullptr};

    QGroupBox* m_dns_group{nullptr};
    QLabel* m_dns_preset_lbl{nullptr};
    QComboBox* m_dns_preset{nullptr};
    QLabel* m_dns1_lbl{nullptr};
    QLineEdit* m_dns1_edit{nullptr};
    QLabel* m_dns2_lbl{nullptr};
    QLineEdit* m_dns2_edit{nullptr};
    QCheckBox* m_block_telemetry{nullptr};

    QGroupBox* m_netcode_group{nullptr};
    QCheckBox* m_tcp_nodelay{nullptr};
    QLabel* m_sockbuf_lbl{nullptr};
    QSpinBox* m_sockbuf_spin{nullptr};
    QLabel* m_mtu_lbl{nullptr};
    QSpinBox* m_mtu_spin{nullptr};
    QLabel* m_proxy_mode_lbl{nullptr};
    QComboBox* m_proxy_mode{nullptr};
    QLabel* m_proxy_host_lbl{nullptr};
    QLineEdit* m_proxy_host_edit{nullptr};
    QLabel* m_proxy_port_lbl{nullptr};
    QSpinBox* m_proxy_port_spin{nullptr};

    QGroupBox* m_diag_group{nullptr};
    QPushButton* m_diag_btn{nullptr};
    QLabel* m_diag_result_lbl{nullptr};
    bool m_diag_running{false};
    std::vector<Network::NetworkInterface> m_cached_ifaces;
};
