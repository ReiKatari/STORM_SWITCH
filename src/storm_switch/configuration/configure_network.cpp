// SPDX-FileCopyrightText: Copyright 2026 STORM TEAM
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2019 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <mutex>
#include <QCheckBox>
#include <QComboBox>
#include <QElapsedTimer>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMetaObject>
#include <QPointer>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTcpSocket>
#include <QtConcurrent/QtConcurrent>

#include "common/settings.h"
#include "core/core.h"
#include "core/internal_network/network_interface.h"
#include "storm_switch/common/storm_design_engine.h"
#include "storm_switch/common/storm_lang.h"
#include "storm_switch/configuration/configure_network.h"
#include "ui_configure_network.h"

ConfigureNetwork::ConfigureNetwork(const Core::System& system_, QWidget* parent)
    : QWidget(parent), ui(std::make_unique<Ui::ConfigureNetwork>()), system{system_} {
    ui->setupUi(this);
    BuildAdvancedCards();
    RefreshInterfacesAndStatus();
    this->SetConfiguration();
    RetranslateUI();
}

ConfigureNetwork::~ConfigureNetwork() = default;

void ConfigureNetwork::BuildAdvancedCards() {
    auto* container = ui->scrollAreaWidgetContents;

    // P0-22: Hide duplicate airplane_mode checkbox; m_network_mode dropdown is the single source of truth
    ui->airplane_mode->setVisible(false);

    // Enhance General card (ui->gridLayout_2): Network Mode on row 0, Refresh button + live IPv4 badge
    m_mode_lbl = new QLabel(ui->groupBox_2);
    m_network_mode = new QComboBox(ui->groupBox_2);
    ui->gridLayout_2->addWidget(m_mode_lbl, 0, 0);
    ui->gridLayout_2->addWidget(m_network_mode, 0, 1);

    auto* iface_tools_row = new QHBoxLayout();
    m_refresh_iface_btn = new QPushButton(ui->groupBox_2);
    m_iface_status_lbl = new QLabel(ui->groupBox_2);
    StormDesign::ApplyDynamicProperty(m_iface_status_lbl, "stormTone", QStringLiteral("accent"));
    iface_tools_row->addWidget(m_refresh_iface_btn, 0);
    iface_tools_row->addWidget(m_iface_status_lbl, 1);
    ui->gridLayout_2->addLayout(iface_tools_row, 3, 0, 1, 2);

    connect(m_network_mode, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this](int idx) {
                const QSignalBlocker blocker(ui->airplane_mode);
                ui->airplane_mode->setChecked(idx == static_cast<int>(Settings::NetworkMode::Offline));
            });
    connect(m_refresh_iface_btn, &QPushButton::clicked, this,
            [this]() { RefreshInterfacesAndStatus(true); });
    connect(ui->network_interface, &QComboBox::currentTextChanged, this,
            [this](const QString&) { UpdateSelectedInterfaceStatus(); });

    // Card 2: DNS and Privacy
    m_dns_group = new QGroupBox(container);
    auto* dns_grid = new QGridLayout(m_dns_group);
    m_dns_preset_lbl = new QLabel(m_dns_group);
    m_dns_preset = new QComboBox(m_dns_group);
    m_dns1_lbl = new QLabel(m_dns_group);
    m_dns1_edit = new QLineEdit(m_dns_group);
    m_dns1_edit->setPlaceholderText(QStringLiteral("1.1.1.1"));
    m_dns2_lbl = new QLabel(m_dns_group);
    m_dns2_edit = new QLineEdit(m_dns_group);
    m_dns2_edit->setPlaceholderText(QStringLiteral("8.8.8.8"));
    m_block_telemetry = new QCheckBox(m_dns_group);

    dns_grid->addWidget(m_dns_preset_lbl, 0, 0);
    dns_grid->addWidget(m_dns_preset, 0, 1);
    dns_grid->addWidget(m_dns1_lbl, 1, 0);
    dns_grid->addWidget(m_dns1_edit, 1, 1);
    dns_grid->addWidget(m_dns2_lbl, 2, 0);
    dns_grid->addWidget(m_dns2_edit, 2, 1);
    dns_grid->addWidget(m_block_telemetry, 3, 0, 1, 2);
    ui->verticalLayout_3->addWidget(m_dns_group);

    connect(m_dns_preset, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this](int) { SyncDnsPresetFields(); });

    // Card 3: Low-Latency Netcode and Proxy
    m_netcode_group = new QGroupBox(container);
    auto* net_grid = new QGridLayout(m_netcode_group);
    m_tcp_nodelay = new QCheckBox(m_netcode_group);
    m_sockbuf_lbl = new QLabel(m_netcode_group);
    m_sockbuf_spin = new QSpinBox(m_netcode_group);
    m_sockbuf_spin->setRange(64, 2048);
    m_sockbuf_spin->setSingleStep(64);
    m_sockbuf_spin->setSuffix(QStringLiteral(" KB"));
    m_mtu_lbl = new QLabel(m_netcode_group);
    m_mtu_spin = new QSpinBox(m_netcode_group);
    m_mtu_spin->setRange(576, 1500);
    m_mtu_spin->setSingleStep(20);
    m_proxy_mode_lbl = new QLabel(m_netcode_group);
    m_proxy_mode = new QComboBox(m_netcode_group);
    m_proxy_host_lbl = new QLabel(m_netcode_group);
    m_proxy_host_edit = new QLineEdit(m_netcode_group);
    m_proxy_host_edit->setPlaceholderText(QStringLiteral("127.0.0.1"));
    m_proxy_port_lbl = new QLabel(m_netcode_group);
    m_proxy_port_spin = new QSpinBox(m_netcode_group);
    m_proxy_port_spin->setRange(1, 65535);

    net_grid->addWidget(m_tcp_nodelay, 0, 0, 1, 2);
    net_grid->addWidget(m_sockbuf_lbl, 1, 0);
    net_grid->addWidget(m_sockbuf_spin, 1, 1);
    net_grid->addWidget(m_mtu_lbl, 2, 0);
    net_grid->addWidget(m_mtu_spin, 2, 1);
    net_grid->addWidget(m_proxy_mode_lbl, 3, 0);
    net_grid->addWidget(m_proxy_mode, 3, 1);
    net_grid->addWidget(m_proxy_host_lbl, 4, 0);
    net_grid->addWidget(m_proxy_host_edit, 4, 1);
    net_grid->addWidget(m_proxy_port_lbl, 5, 0);
    net_grid->addWidget(m_proxy_port_spin, 5, 1);
    ui->verticalLayout_3->addWidget(m_netcode_group);

    connect(m_proxy_mode, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this](int) { SyncProxyFields(); });

    // Card 4: Live Network Diagnostics
    m_diag_group = new QGroupBox(container);
    auto* diag_layout = new QVBoxLayout(m_diag_group);
    m_diag_btn = new QPushButton(m_diag_group);
    m_diag_result_lbl = new QLabel(m_diag_group);
    m_diag_result_lbl->setWordWrap(true);
    StormDesign::ApplyDynamicProperty(m_diag_result_lbl, "stormTone", QStringLiteral("muted"));
    diag_layout->addWidget(m_diag_btn);
    diag_layout->addWidget(m_diag_result_lbl);
    ui->verticalLayout_3->addWidget(m_diag_group);

    connect(m_diag_btn, &QPushButton::clicked, this, &ConfigureNetwork::RunDiagnosticsProbe);
}

namespace {
std::mutex s_iface_cache_mutex;
std::vector<Network::NetworkInterface> s_iface_cache;
bool s_iface_cache_valid = false;
} // namespace

void ConfigureNetwork::ApplyInterfaceList(const std::vector<Network::NetworkInterface>& ifaces) {
    m_cached_ifaces = ifaces;
    const QString prev = ui->network_interface->currentText().isEmpty()
                             ? QString::fromStdString(Settings::values.network_interface.GetValue())
                             : ui->network_interface->currentText();
    {
        const QSignalBlocker blocker(ui->network_interface);
        ui->network_interface->clear();
        for (const auto& iface : ifaces) {
            ui->network_interface->addItem(QString::fromStdString(iface.name));
        }
        if (!prev.isEmpty()) {
            if (ui->network_interface->findText(prev) == -1) {
                ui->network_interface->addItem(prev);
            }
            ui->network_interface->setCurrentText(prev);
        }
    }
    UpdateSelectedInterfaceStatus();
}

void ConfigureNetwork::UpdateSelectedInterfaceStatus() {
    const QString cur = ui->network_interface->currentText().isEmpty()
                            ? QString::fromStdString(Settings::values.network_interface.GetValue())
                            : ui->network_interface->currentText();
    QString active_ip = QStringLiteral("-");
    for (const auto& iface : m_cached_ifaces) {
        const QString qname = QString::fromStdString(iface.name);
        if (qname == cur || (cur.isEmpty() && active_ip == QStringLiteral("-"))) {
            const u8* b = reinterpret_cast<const u8*>(&iface.ip_address);
            active_ip = QStringLiteral("%1.%2.%3.%4").arg(b[0]).arg(b[1]).arg(b[2]).arg(b[3]);
            if (qname == cur) {
                break;
            }
        }
    }
    if (m_iface_status_lbl) {
        m_iface_status_lbl->setText(
            StormLang(QStringLiteral("IPv4 адаптера: %1 (найдено: %2)"),
                      QStringLiteral("Adapter IPv4: %1 (found: %2)"))
                .arg(active_ip)
                .arg(static_cast<int>(m_cached_ifaces.size())));
    }
}

void ConfigureNetwork::RefreshInterfacesAndStatus(bool force_probe) {
    if (!force_probe) {
        std::scoped_lock lk(s_iface_cache_mutex);
        if (s_iface_cache_valid) {
            ApplyInterfaceList(s_iface_cache);
            return;
        }
    }

    const QString prev = ui->network_interface->currentText().isEmpty()
                             ? QString::fromStdString(Settings::values.network_interface.GetValue())
                             : ui->network_interface->currentText();
    if (!prev.isEmpty() && ui->network_interface->findText(prev) == -1) {
        const QSignalBlocker blocker(ui->network_interface);
        ui->network_interface->addItem(prev);
        ui->network_interface->setCurrentText(prev);
    }

    QPointer<ConfigureNetwork> self(this);
    (void)QtConcurrent::run([self]() {
        auto ifaces = Network::GetAvailableNetworkInterfaces();
        {
            std::scoped_lock lk(s_iface_cache_mutex);
            s_iface_cache = ifaces;
            s_iface_cache_valid = true;
        }
        if (!self) {
            return;
        }
        QMetaObject::invokeMethod(
            self.data(),
            [self, ifaces = std::move(ifaces)]() {
                if (self) {
                    self->ApplyInterfaceList(ifaces);
                }
            },
            Qt::QueuedConnection);
    });
}

void ConfigureNetwork::SyncDnsPresetFields() {
    if (!m_dns_preset || !m_dns1_edit || !m_dns2_edit) {
        return;
    }
    const auto preset = static_cast<Settings::DnsPreset>(m_dns_preset->currentIndex());
    const bool is_custom = (preset == Settings::DnsPreset::Custom);
    m_dns1_edit->setEnabled(is_custom);
    m_dns2_edit->setEnabled(is_custom);
    switch (preset) {
    case Settings::DnsPreset::Cloudflare:
        m_dns1_edit->setText(QStringLiteral("1.1.1.1"));
        m_dns2_edit->setText(QStringLiteral("1.0.0.1"));
        break;
    case Settings::DnsPreset::Google:
        m_dns1_edit->setText(QStringLiteral("8.8.8.8"));
        m_dns2_edit->setText(QStringLiteral("8.8.4.4"));
        break;
    case Settings::DnsPreset::Quad9:
        m_dns1_edit->setText(QStringLiteral("9.9.9.9"));
        m_dns2_edit->setText(QStringLiteral("149.112.112.112"));
        break;
    case Settings::DnsPreset::AdGuard:
        m_dns1_edit->setText(QStringLiteral("94.140.14.14"));
        m_dns2_edit->setText(QStringLiteral("94.140.15.15"));
        break;
    case Settings::DnsPreset::StormSmartDns:
        m_dns1_edit->setText(QStringLiteral("87.255.6.63"));
        m_dns2_edit->setText(QStringLiteral("1.1.1.1"));
        break;
    case Settings::DnsPreset::Auto:
        m_dns1_edit->setText(QStringLiteral("1.1.1.1"));
        m_dns2_edit->setText(QStringLiteral("8.8.8.8"));
        break;
    case Settings::DnsPreset::Custom:
        break;
    }
}

void ConfigureNetwork::SyncProxyFields() {
    if (!m_proxy_mode || !m_proxy_host_edit || !m_proxy_port_spin) {
        return;
    }
    const bool enabled = (m_proxy_mode->currentIndex() != static_cast<int>(Settings::ProxyMode::None));
    m_proxy_host_edit->setEnabled(enabled);
    m_proxy_port_spin->setEnabled(enabled);
}

void ConfigureNetwork::RunDiagnosticsProbe() {
    if (m_diag_running) {
        return;
    }
    m_diag_running = true;
    m_diag_btn->setEnabled(false);
    m_diag_result_lbl->setText(StormLang(
        QStringLiteral("Проверка подключения и задержки узлов..."),
        QStringLiteral("Probing network endpoints and latency...")));

    QPointer<ConfigureNetwork> self(this);
    (void)QtConcurrent::run([self]() {
        auto probe_host = [](const QString& host, quint16 port) -> QString {
            QTcpSocket sock;
            QElapsedTimer timer;
            timer.start();
            sock.connectToHost(host, port);
            if (sock.waitForConnected(2500)) {
                const qint64 ms = timer.elapsed();
                sock.disconnectFromHost();
                return QStringLiteral("%1: OK (%2 ms)").arg(host).arg(ms);
            }
            return QStringLiteral("%1: FAIL").arg(host);
        };
        const QString r1 = probe_host(QStringLiteral("1.1.1.1"), 443);
        const QString r2 = probe_host(QStringLiteral("stormgamesworld.ru"), 443);
        const QString r3 = probe_host(QStringLiteral("github.com"), 443);
        const QString summary = QStringLiteral("%1 | %2 | %3").arg(r1, r2, r3);
        QMetaObject::invokeMethod(
            qApp,
            [self, summary]() {
                if (!self) {
                    return;
                }
                self->m_diag_running = false;
                if (self->m_diag_btn) {
                    self->m_diag_btn->setEnabled(true);
                }
                if (self->m_diag_result_lbl) {
                    self->m_diag_result_lbl->setText(summary);
                    StormDesign::ApplyDynamicProperty(self->m_diag_result_lbl, "stormTone", QStringLiteral("success"));
                }
            },
            Qt::QueuedConnection);
    });
}

void ConfigureNetwork::ApplyConfiguration() {
    const bool is_offline = m_network_mode &&
                            (m_network_mode->currentIndex() == static_cast<int>(Settings::NetworkMode::Offline));
    if (Settings::IsConfiguringGlobal()) {
        Settings::values.airplane_mode.SetGlobal(true);
        if (!system.IsPoweredOn()) {
            Settings::values.network_interface =
                ui->network_interface->currentText().toStdString();
        }
        Settings::values.airplane_mode = is_offline;
        if (m_network_mode) {
            Settings::values.network_mode =
                static_cast<Settings::NetworkMode>(m_network_mode->currentIndex());
        }
        if (m_dns_preset) {
            Settings::values.dns_preset =
                static_cast<Settings::DnsPreset>(m_dns_preset->currentIndex());
        }
        if (m_dns1_edit) {
            Settings::values.custom_dns_primary = m_dns1_edit->text().trimmed().toStdString();
        }
        if (m_dns2_edit) {
            Settings::values.custom_dns_secondary = m_dns2_edit->text().trimmed().toStdString();
        }
        if (m_block_telemetry) {
            Settings::values.block_nintendo_telemetry = m_block_telemetry->isChecked();
        }
        if (m_tcp_nodelay) {
            Settings::values.tcp_nodelay = m_tcp_nodelay->isChecked();
        }
        if (m_sockbuf_spin) {
            Settings::values.socket_buffer_kb = m_sockbuf_spin->value();
        }
        if (m_mtu_spin) {
            Settings::values.network_mtu = m_mtu_spin->value();
        }
        if (m_proxy_mode) {
            Settings::values.proxy_mode =
                static_cast<Settings::ProxyMode>(m_proxy_mode->currentIndex());
        }
        if (m_proxy_host_edit) {
            Settings::values.proxy_host = m_proxy_host_edit->text().trimmed().toStdString();
        }
        if (m_proxy_port_spin) {
            Settings::values.proxy_port = m_proxy_port_spin->value();
        }
    } else {
        const bool checked = is_offline;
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

    const int cur_mode = m_network_mode ? m_network_mode->currentIndex() : 1;
    const int cur_dns = m_dns_preset ? m_dns_preset->currentIndex() : 0;
    const int cur_proxy = m_proxy_mode ? m_proxy_mode->currentIndex() : 0;

    if (m_mode_lbl) {
        m_mode_lbl->setText(StormLang(QStringLiteral("Режим сети:"), QStringLiteral("Network Mode:")));
    }
    if (m_network_mode) {
        const QSignalBlocker blocker(m_network_mode);
        m_network_mode->clear();
        m_network_mode->addItem(StormLang(QStringLiteral("Офлайн (Режим полёта)"), QStringLiteral("Offline (Airplane Mode)")));
        m_network_mode->addItem(StormLang(QStringLiteral("Локальная сеть (LAN / LDN)"), QStringLiteral("Local Wireless (LAN / LDN)")));
        m_network_mode->addItem(StormLang(QStringLiteral("Ретранслятор комнат"), QStringLiteral("Multiplayer Room Relay")));
        m_network_mode->addItem(QStringLiteral("Switch 2 Online / NPLN"));
        m_network_mode->setCurrentIndex(std::clamp(cur_mode, 0, m_network_mode->count() - 1));
    }
    if (m_refresh_iface_btn) {
        m_refresh_iface_btn->setText(StormLang(QStringLiteral("Обновить адаптеры"), QStringLiteral("Refresh Adapters")));
    }

    if (m_dns_group) {
        m_dns_group->setTitle(StormLang(QStringLiteral("DNS и приватность"), QStringLiteral("DNS and Privacy")));
    }
    if (m_dns_preset_lbl) {
        m_dns_preset_lbl->setText(StormLang(QStringLiteral("Профиль DNS:"), QStringLiteral("DNS Preset:")));
    }
    if (m_dns_preset) {
        const QSignalBlocker blocker(m_dns_preset);
        m_dns_preset->clear();
        m_dns_preset->addItem(StormLang(QStringLiteral("Авто (Системный / Smart)"), QStringLiteral("Auto (System / Smart)")));
        m_dns_preset->addItem(QStringLiteral("Cloudflare (1.1.1.1)"));
        m_dns_preset->addItem(QStringLiteral("Google Public DNS (8.8.8.8)"));
        m_dns_preset->addItem(StormLang(QStringLiteral("Quad9 Безопасный (9.9.9.9)"), QStringLiteral("Quad9 Security (9.9.9.9)")));
        m_dns_preset->addItem(QStringLiteral("AdGuard DNS (94.140.14.14)"));
        m_dns_preset->addItem(QStringLiteral("STORM SmartDNS (87.255.6.63)"));
        m_dns_preset->addItem(StormLang(QStringLiteral("Пользовательский DNS"), QStringLiteral("Custom DNS")));
        m_dns_preset->setCurrentIndex(std::clamp(cur_dns, 0, m_dns_preset->count() - 1));
    }
    if (m_dns1_lbl) m_dns1_lbl->setText(StormLang(QStringLiteral("Основной DNS:"), QStringLiteral("Primary DNS:")));
    if (m_dns2_lbl) m_dns2_lbl->setText(StormLang(QStringLiteral("Резервный DNS:"), QStringLiteral("Secondary DNS:")));
    if (m_block_telemetry) {
        m_block_telemetry->setText(StormLang(
            QStringLiteral("Блокировать телеметрию и серверы аналитики Nintendo"),
            QStringLiteral("Block Nintendo Telemetry and Analytics")));
    }

    if (m_netcode_group) {
        m_netcode_group->setTitle(StormLang(QStringLiteral("Сетевой стек и прокси"), QStringLiteral("Low-Latency Netcode and Proxy")));
    }
    if (m_tcp_nodelay) {
        m_tcp_nodelay->setText(StormLang(QStringLiteral("Низкая задержка TCP (TCP_NODELAY)"), QStringLiteral("Low-Latency TCP (TCP_NODELAY)")));
    }
    if (m_sockbuf_lbl) m_sockbuf_lbl->setText(StormLang(QStringLiteral("Буфер сокетов (КБ):"), QStringLiteral("Socket Buffer Size (KB):")));
    if (m_mtu_lbl) m_mtu_lbl->setText(StormLang(QStringLiteral("MTU сети:"), QStringLiteral("Network MTU:")));
    if (m_proxy_mode_lbl) m_proxy_mode_lbl->setText(StormLang(QStringLiteral("Режим прокси:"), QStringLiteral("Proxy Mode:")));
    if (m_proxy_mode) {
        const QSignalBlocker blocker(m_proxy_mode);
        m_proxy_mode->clear();
        m_proxy_mode->addItem(StormLang(QStringLiteral("Без прокси"), QStringLiteral("No Proxy")));
        m_proxy_mode->addItem(StormLang(QStringLiteral("HTTP-прокси"), QStringLiteral("HTTP Proxy")));
        m_proxy_mode->addItem(StormLang(QStringLiteral("SOCKS5-прокси"), QStringLiteral("SOCKS5 Proxy")));
        m_proxy_mode->setCurrentIndex(std::clamp(cur_proxy, 0, m_proxy_mode->count() - 1));
    }
    if (m_proxy_host_lbl) m_proxy_host_lbl->setText(StormLang(QStringLiteral("Адрес прокси:"), QStringLiteral("Proxy Host:")));
    if (m_proxy_port_lbl) m_proxy_port_lbl->setText(StormLang(QStringLiteral("Порт прокси:"), QStringLiteral("Proxy Port:")));

    if (m_diag_group) m_diag_group->setTitle(StormLang(QStringLiteral("Режим сети и диагностика"), QStringLiteral("Network Mode and Diagnostics")));
    if (m_diag_btn) m_diag_btn->setText(StormLang(QStringLiteral("Проверить сеть и пинг"), QStringLiteral("Run Network and Ping Check")));
    if (m_diag_result_lbl && !m_diag_running && m_diag_result_lbl->text().isEmpty()) {
        m_diag_result_lbl->setText(StormLang(
            QStringLiteral("Нажмите кнопку выше для проверки пинга к 1.1.1.1, stormgamesworld.ru и GitHub."),
            QStringLiteral("Click the button above to test latency to 1.1.1.1, stormgamesworld.ru, and GitHub.")));
    }
}

void ConfigureNetwork::SetConfiguration() {
    const bool runtime_lock = !system.IsPoweredOn();
    const bool is_global = Settings::IsConfiguringGlobal();
    auto const network_interface = Settings::values.network_interface.GetValue();
    auto const airplane_mode = Settings::values.airplane_mode.GetValue();
    const QString iface_qstr = QString::fromStdString(network_interface);
    if (!iface_qstr.isEmpty() && ui->network_interface->findText(iface_qstr) == -1) {
        ui->network_interface->addItem(iface_qstr);
    }
    ui->network_interface->setCurrentText(iface_qstr);
    ui->network_interface->setEnabled(runtime_lock && is_global);
    ui->airplane_mode->setChecked(airplane_mode);

    if (m_network_mode) {
        const QSignalBlocker blocker(m_network_mode);
        int mode_idx = static_cast<int>(Settings::values.network_mode.GetValue());
        if (airplane_mode) {
            mode_idx = static_cast<int>(Settings::NetworkMode::Offline);
        } else if (mode_idx == static_cast<int>(Settings::NetworkMode::Offline)) {
            mode_idx = static_cast<int>(Settings::NetworkMode::LanLdn);
        }
        m_network_mode->setCurrentIndex(mode_idx);
        m_network_mode->setEnabled(true);
    }
    if (m_dns_preset) {
        const QSignalBlocker blocker(m_dns_preset);
        m_dns_preset->setCurrentIndex(static_cast<int>(Settings::values.dns_preset.GetValue()));
        m_dns_preset->setEnabled(is_global);
    }
    if (m_dns1_edit) {
        m_dns1_edit->setText(QString::fromStdString(Settings::values.custom_dns_primary.GetValue()));
    }
    if (m_dns2_edit) {
        m_dns2_edit->setText(QString::fromStdString(Settings::values.custom_dns_secondary.GetValue()));
    }
    SyncDnsPresetFields();
    if (m_block_telemetry) {
        m_block_telemetry->setChecked(Settings::values.block_nintendo_telemetry.GetValue());
        m_block_telemetry->setEnabled(is_global);
    }
    if (m_tcp_nodelay) {
        m_tcp_nodelay->setChecked(Settings::values.tcp_nodelay.GetValue());
        m_tcp_nodelay->setEnabled(is_global);
    }
    if (m_sockbuf_spin) {
        m_sockbuf_spin->setValue(Settings::values.socket_buffer_kb.GetValue());
        m_sockbuf_spin->setEnabled(is_global);
    }
    if (m_mtu_spin) {
        m_mtu_spin->setValue(Settings::values.network_mtu.GetValue());
        m_mtu_spin->setEnabled(is_global);
    }
    if (m_proxy_mode) {
        const QSignalBlocker blocker(m_proxy_mode);
        m_proxy_mode->setCurrentIndex(static_cast<int>(Settings::values.proxy_mode.GetValue()));
        m_proxy_mode->setEnabled(is_global);
    }
    if (m_proxy_host_edit) {
        m_proxy_host_edit->setText(QString::fromStdString(Settings::values.proxy_host.GetValue()));
    }
    if (m_proxy_port_spin) {
        m_proxy_port_spin->setValue(Settings::values.proxy_port.GetValue());
    }
    SyncProxyFields();
}
