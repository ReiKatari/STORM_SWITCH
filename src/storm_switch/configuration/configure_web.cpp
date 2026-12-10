// SPDX-FileCopyrightText: Copyright 2026 STORM TEAM
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2017 Citra Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <filesystem>
#include <QCheckBox>
#include <QComboBox>
#include <QElapsedTimer>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QMetaObject>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QSpinBox>
#include <QTcpSocket>
#include <QVBoxLayout>
#include "storm_switch/common/storm_lang.h"
#include "storm_switch/configuration/configure_web.h"

#if QT_VERSION_MAJOR >= 6
#include <QRegularExpressionValidator>
#else
#include <QRegExpValidator>
#endif

#include <QtConcurrentRun>
#include "common/fs/path_util.h"
#include "common/settings.h"
#include "qt_common/config/uisettings.h"
#include "ui_configure_web.h"

ConfigureWeb::ConfigureWeb(QWidget* parent)
    : QWidget(parent), ui(std::make_unique<Ui::ConfigureWeb>()), m_rng{QRandomGenerator::system()} {
    ui->setupUi(this);

    QString user_regex = QStringLiteral(".{4,20}");
    QString token_regex = QStringLiteral("[a-z]{48}");

#if QT_VERSION_MAJOR >= 6
    QRegularExpressionValidator* username_validator = new QRegularExpressionValidator(this);
    QRegularExpressionValidator* token_validator = new QRegularExpressionValidator(this);

    username_validator->setRegularExpression(QRegularExpression(user_regex));
    token_validator->setRegularExpression(QRegularExpression(token_regex));
#else
    QRegExpValidator* username_validator = new QRegExpValidator(this);
    QRegExpValidator* token_validator = new QRegExpValidator(this);

    username_validator->setRegExp(QRegExp(user_regex));
    token_validator->setRegExp(QRegExp(token_regex));
#endif

    ui->edit_username->setValidator(username_validator);
    ui->edit_token->setValidator(token_validator);

    connect(ui->edit_username, &QLineEdit::textChanged, this, &ConfigureWeb::VerifyLogin);
    connect(ui->edit_token, &QLineEdit::textChanged, this, &ConfigureWeb::VerifyLogin);
    connect(ui->button_generate, &QPushButton::clicked, this, &ConfigureWeb::GenerateToken);

#ifndef USE_DISCORD_PRESENCE
    ui->discord_group->setVisible(false);
#endif

    BuildAdvancedWebControls();
    SetConfiguration();
    RetranslateUI();
}

ConfigureWeb::~ConfigureWeb() = default;

void ConfigureWeb::BuildAdvancedWebControls() {
    // Web API Server row inside groupBoxWebConfig
    m_web_api_lbl = new QLabel(ui->groupBoxWebConfig);
    m_web_api_edit = new QLineEdit(ui->groupBoxWebConfig);
    m_web_api_edit->setPlaceholderText(QStringLiteral("api.ynet-fun.xyz"));
    m_web_api_reset_btn = new QPushButton(ui->groupBoxWebConfig);
    ui->gridLayoutYuzuUsername->addWidget(m_web_api_lbl, 3, 0);
    ui->gridLayoutYuzuUsername->addWidget(m_web_api_edit, 3, 1, 1, 4);
    ui->gridLayoutYuzuUsername->addWidget(m_web_api_reset_btn, 3, 5);
    connect(m_web_api_reset_btn, &QPushButton::clicked, this, [this]() {
        m_web_api_edit->setText(QStringLiteral("api.ynet-fun.xyz"));
    });

    // Card: Mirrors, Cache and Downloads
    m_mirrors_group = new QGroupBox(ui->scrollAreaWidgetContents);
    auto* grid = new QGridLayout(m_mirrors_group);

    m_mirror_lbl = new QLabel(m_mirrors_group);
    m_mirror_combo = new QComboBox(m_mirrors_group);
    m_timeout_lbl = new QLabel(m_mirrors_group);
    m_timeout_spin = new QSpinBox(m_mirrors_group);
    m_timeout_spin->setRange(5, 60);
    m_conns_lbl = new QLabel(m_mirrors_group);
    m_conns_spin = new QSpinBox(m_mirrors_group);
    m_conns_spin->setRange(1, 16);
    m_cache_check = new QCheckBox(m_mirrors_group);

    auto* btn_row = new QHBoxLayout();
    m_clear_cache_btn = new QPushButton(m_mirrors_group);
    m_test_mirrors_btn = new QPushButton(m_mirrors_group);
    btn_row->addWidget(m_test_mirrors_btn);
    btn_row->addWidget(m_clear_cache_btn);
    btn_row->addStretch(1);

    m_mirrors_status_lbl = new QLabel(m_mirrors_group);
    m_mirrors_status_lbl->setWordWrap(true);
    m_mirrors_status_lbl->setStyleSheet(QStringLiteral("color: #94A3B8; font-size: 11px;"));

    grid->addWidget(m_mirror_lbl, 0, 0);
    grid->addWidget(m_mirror_combo, 0, 1);
    grid->addWidget(m_timeout_lbl, 1, 0);
    grid->addWidget(m_timeout_spin, 1, 1);
    grid->addWidget(m_conns_lbl, 2, 0);
    grid->addWidget(m_conns_spin, 2, 1);
    grid->addWidget(m_cache_check, 3, 0, 1, 2);
    grid->addLayout(btn_row, 4, 0, 1, 2);
    grid->addWidget(m_mirrors_status_lbl, 5, 0, 1, 2);

    const int insert_idx = std::max(0, ui->verticalLayout->count() - 1);
    ui->verticalLayout->insertWidget(insert_idx, m_mirrors_group);

    connect(m_clear_cache_btn, &QPushButton::clicked, this, &ConfigureWeb::ClearWebCache);
    connect(m_test_mirrors_btn, &QPushButton::clicked, this, &ConfigureWeb::TestMirrorsLatency);
}

void ConfigureWeb::ClearWebCache() {
    std::error_code ec;
    const auto cache_dir = Common::FS::GetEdenPath(Common::FS::EdenPath::CacheDir);
    std::size_t removed = 0;
    for (const auto* name : {"sgw_downloaded_index_v2.json", "storm_catalog_cache.json"}) {
        if (std::filesystem::remove(cache_dir / name, ec)) {
            ++removed;
        }
    }
    const auto removed_dir = std::filesystem::remove_all(cache_dir / "storm_web", ec);
    if (removed_dir != static_cast<std::uintmax_t>(-1)) {
        removed += static_cast<std::size_t>(removed_dir);
    }
    if (m_mirrors_status_lbl) {
        m_mirrors_status_lbl->setStyleSheet(
            QStringLiteral("color: #34D399; font-size: 11px; font-weight: 600;"));
        m_mirrors_status_lbl->setText(
            StormLang(QStringLiteral("Кэш веба и каталогов очищен (объектов удалено: %1)."),
                      QStringLiteral("Web and catalog cache cleared (removed entries: %1)."))
                .arg(static_cast<int>(removed)));
    }
}

void ConfigureWeb::TestMirrorsLatency() {
    if (m_probe_running) {
        return;
    }
    m_probe_running = true;
    m_test_mirrors_btn->setEnabled(false);
    m_mirrors_status_lbl->setText(
        StormLang(QStringLiteral("Проверка отклика зеркал..."),
                  QStringLiteral("Testing mirror latency...")));

    const QString api_host = m_web_api_edit ? m_web_api_edit->text().trimmed()
                                            : QStringLiteral("api.ynet-fun.xyz");
    QPointer<ConfigureWeb> self(this);
    (void)QtConcurrent::run([self, api_host]() {
        auto probe = [](const QString& host, quint16 port) -> QString {
            if (host.isEmpty()) {
                return {};
            }
            QTcpSocket sock;
            QElapsedTimer timer;
            timer.start();
            sock.connectToHost(host, port);
            if (sock.waitForConnected(2500)) {
                const qint64 ms = timer.elapsed();
                sock.disconnectFromHost();
                return QStringLiteral("%1: %2 ms").arg(host).arg(ms);
            }
            return QStringLiteral("%1: OFF").arg(host);
        };
        const QString sgw = probe(QStringLiteral("stormgamesworld.ru"), 443);
        const QString gh = probe(QStringLiteral("github.com"), 443);
        const QString api = probe(api_host, 443);
        const QString text = QStringLiteral("%1 | %2 | %3").arg(sgw, gh, api);
        QMetaObject::invokeMethod(
            qApp,
            [self, text]() {
                if (!self) {
                    return;
                }
                self->m_probe_running = false;
                if (self->m_test_mirrors_btn) {
                    self->m_test_mirrors_btn->setEnabled(true);
                }
                if (self->m_mirrors_status_lbl) {
                    self->m_mirrors_status_lbl->setStyleSheet(
                        QStringLiteral("color: #38BDF8; font-size: 11px; font-weight: 600;"));
                    self->m_mirrors_status_lbl->setText(text);
                }
            },
            Qt::QueuedConnection);
    });
}

void ConfigureWeb::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) {
        RetranslateUI();
    }

    QWidget::changeEvent(event);
}

void ConfigureWeb::RetranslateUI() {
    ui->retranslateUi(this);
    ui->groupBoxWebConfig->setTitle(
        StormLang(QStringLiteral("Веб-сервис STORM SWITCH"),
                  QStringLiteral("STORM SWITCH Web Service")));
    ui->groupBoxNx2Online->setTitle(
        StormLang(QStringLiteral("Сервер Switch 2 Online / NPLN (playDB-CNT)"),
                  QStringLiteral("Switch 2 Online / NPLN Server (playDB-CNT)")));
    ui->label_nx2_server->setText(
        StormLang(QStringLiteral("Сервер / IP (хост-заглушка):"),
                  QStringLiteral("Server / IP (Stub Host):")));
    ui->label_nx2_hosts->setText(
        StormLang(QStringLiteral("Маски хостов:"),
                  QStringLiteral("Host Masks:")));
    ui->label_nx2_info->setText(
        StormLang(QStringLiteral("Перенаправляет сетевой трафик Switch 2 NPLN и сетевых тестов (The Duskbloods CNT) на локальный сервер-заглушку."),
                  QStringLiteral("Routes Switch 2 NPLN and network playtest traffic (The Duskbloods CNT) to a local stub server.")));

    if (m_web_api_lbl) {
        m_web_api_lbl->setText(StormLang(QStringLiteral("Сервер Web API:"), QStringLiteral("Web API Server:")));
    }
    if (m_web_api_reset_btn) {
        m_web_api_reset_btn->setText(StormLang(QStringLiteral("Сброс"), QStringLiteral("Reset")));
    }

    const int cur_mirror = m_mirror_combo ? m_mirror_combo->currentIndex() : 0;
    if (m_mirrors_group) {
        m_mirrors_group->setTitle(StormLang(QStringLiteral("Зеркала, кэш и загрузки"), QStringLiteral("Mirrors, Cache and Downloads")));
    }
    if (m_mirror_lbl) {
        m_mirror_lbl->setText(StormLang(QStringLiteral("Источник и зеркало:"), QStringLiteral("Mirror Source:")));
    }
    if (m_mirror_combo) {
        const QSignalBlocker blocker(m_mirror_combo);
        m_mirror_combo->clear();
        m_mirror_combo->addItem(StormLang(QStringLiteral("Авто (Быстрейшее зеркало)"), QStringLiteral("Auto (Fastest Available)")));
        m_mirror_combo->addItem(QStringLiteral("GitHub Releases"));
        m_mirror_combo->addItem(QStringLiteral("STORM GAMES WORLD"));
        m_mirror_combo->setCurrentIndex(std::clamp(cur_mirror, 0, m_mirror_combo->count() - 1));
    }
    if (m_timeout_lbl) m_timeout_lbl->setText(StormLang(QStringLiteral("Тайм-аут HTTP (сек):"), QStringLiteral("HTTP Timeout (sec):")));
    if (m_timeout_spin) m_timeout_spin->setSuffix(StormLang(QStringLiteral(" с"), QStringLiteral(" s")));
    if (m_conns_lbl) m_conns_lbl->setText(StormLang(QStringLiteral("Параллельные потоки:"), QStringLiteral("Parallel Connections:")));
    if (m_cache_check) {
        m_cache_check->setText(StormLang(QStringLiteral("Кэшировать ответы веба и каталогов"), QStringLiteral("Enable Web and Catalog Cache")));
    }
    if (m_clear_cache_btn) {
        m_clear_cache_btn->setText(StormLang(QStringLiteral("Очистить веб-кэш"), QStringLiteral("Clear Web Cache")));
    }
    if (m_test_mirrors_btn) {
        m_test_mirrors_btn->setText(StormLang(QStringLiteral("Проверить пинг зеркал"), QStringLiteral("Test Mirrors Latency")));
    }
}

void ConfigureWeb::SetConfiguration() {
    ui->edit_username->setText(QString::fromStdString(Settings::values.eden_username.GetValue()));
    ui->edit_token->setText(QString::fromStdString(Settings::values.eden_token.GetValue()));
    ui->edit_nx2_online_server->setText(QString::fromStdString(Settings::values.nx2_online_server.GetValue()));
    ui->edit_nx2_online_hosts->setText(QString::fromStdString(Settings::values.nx2_online_hosts.GetValue()));
    if (m_web_api_edit) {
        m_web_api_edit->setText(QString::fromStdString(Settings::values.web_api_url.GetValue()));
    }
    if (m_mirror_combo) {
        const QSignalBlocker blocker(m_mirror_combo);
        m_mirror_combo->setCurrentIndex(static_cast<int>(Settings::values.web_mirror_mode.GetValue()));
    }
    if (m_timeout_spin) {
        m_timeout_spin->setValue(Settings::values.web_timeout_sec.GetValue());
    }
    if (m_conns_spin) {
        m_conns_spin->setValue(Settings::values.web_max_connections.GetValue());
    }
    if (m_cache_check) {
        m_cache_check->setChecked(Settings::values.web_enable_cache.GetValue());
    }

    VerifyLogin();

    ui->toggle_discordrpc->setChecked(UISettings::values.enable_discord_presence.GetValue());
}

void ConfigureWeb::GenerateToken() {
    constexpr size_t length = 48;
    QString set = QStringLiteral("abcdefghijklmnopqrstuvwxyz");
    QString result;

    for (size_t i = 0; i < length; ++i) {
        size_t idx = m_rng->bounded(set.length());
        result.append(set.at(idx));
    }

    ui->edit_token->setText(result);
}

void ConfigureWeb::ApplyConfiguration() {
    UISettings::values.enable_discord_presence = ui->toggle_discordrpc->isChecked();
    Settings::values.eden_username = ui->edit_username->text().toStdString();
    Settings::values.eden_token = ui->edit_token->text().toStdString();
    Settings::values.nx2_online_server = ui->edit_nx2_online_server->text().trimmed().toStdString();
    Settings::values.nx2_online_hosts = ui->edit_nx2_online_hosts->text().trimmed().toStdString();
    if (m_web_api_edit) {
        const QString api = m_web_api_edit->text().trimmed();
        Settings::values.web_api_url = (api.isEmpty() ? QStringLiteral("api.ynet-fun.xyz") : api).toStdString();
    }
    if (m_mirror_combo) {
        Settings::values.web_mirror_mode =
            static_cast<Settings::WebMirrorMode>(m_mirror_combo->currentIndex());
    }
    if (m_timeout_spin) {
        Settings::values.web_timeout_sec = m_timeout_spin->value();
    }
    if (m_conns_spin) {
        Settings::values.web_max_connections = m_conns_spin->value();
    }
    if (m_cache_check) {
        Settings::values.web_enable_cache = m_cache_check->isChecked();
    }
}

static QPixmap CreateStatusBadge(bool ok) {
    QPixmap pix(20, 20);
    pix.fill(Qt::transparent);
    {
        QPainter p(&pix);
        p.setRenderHint(QPainter::Antialiasing);

        if (ok) {
            p.setPen(QPen(QColor(16, 185, 129), 1.5));
            p.setBrush(QColor(16, 185, 129, 220));
            p.drawEllipse(2, 2, 16, 16);

            p.setPen(QPen(Qt::white, 2.0));
            p.drawLine(5, 10, 8, 14);
            p.drawLine(8, 14, 15, 6);
        } else {
            p.setPen(QPen(QColor(239, 68, 68), 1.5));
            p.setBrush(QColor(239, 68, 68, 220));
            p.drawEllipse(2, 2, 16, 16);

            p.setPen(QPen(Qt::white, 2.0));
            p.drawLine(6, 6, 14, 14);
            p.drawLine(14, 6, 6, 14);
        }
        p.end();
    }
    return pix;
}

void ConfigureWeb::VerifyLogin() {
    if (!ui || !ui->edit_username || !ui->edit_token ||
        !ui->label_username_verified || !ui->label_token_verified) {
        return;
    }
    const bool username_good = ui->edit_username->hasAcceptableInput();
    const bool token_good = ui->edit_token->hasAcceptableInput();

    ui->label_username_verified->setPixmap(CreateStatusBadge(username_good));
    if (username_good) {
        ui->label_username_verified->setToolTip(
            StormLang(QStringLiteral("Имя пользователя принято"), QStringLiteral("Username accepted")));
    } else {
        ui->label_username_verified->setToolTip(
            StormLang(QStringLiteral("Имя пользователя должно быть от 4 до 20 символов"),
                      QStringLiteral("Username must be between 4 and 20 characters")));
    }

    ui->label_token_verified->setPixmap(CreateStatusBadge(token_good));
    if (token_good) {
        ui->label_token_verified->setToolTip(
            StormLang(QStringLiteral("Токен принят и действителен"), QStringLiteral("Token accepted and valid")));
    } else {
        ui->label_token_verified->setToolTip(
            StormLang(QStringLiteral("Токен должен содержать 48 строчных символов (a-z)"),
                      QStringLiteral("Token must contain 48 lowercase letters (a-z)")));
    }
}

void ConfigureWeb::SetWebServiceConfigEnabled(bool enabled) {
    ui->label_disable_info->setVisible(!enabled);
    ui->groupBoxWebConfig->setEnabled(enabled);
}
