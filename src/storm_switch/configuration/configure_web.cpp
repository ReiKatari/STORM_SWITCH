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
#include "storm_switch/common/storm_network_manager.h"
#include "storm_switch/configuration/configure_web.h"

#if QT_VERSION_MAJOR >= 6
#include <QRegularExpressionValidator>
#else
#include <QRegExpValidator>
#endif

#include <QtConcurrentRun>
#include "common/fs/path_util.h"
#include "common/online_host_whitelist.h"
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
    m_web_api_edit->setPlaceholderText(QStringLiteral("https://api.ynet-fun.xyz"));
    m_web_api_reset_btn = new QPushButton(ui->groupBoxWebConfig);
    ui->gridLayoutYuzuUsername->addWidget(m_web_api_lbl, 3, 0);
    ui->gridLayoutYuzuUsername->addWidget(m_web_api_edit, 3, 1, 1, 4);
    ui->gridLayoutYuzuUsername->addWidget(m_web_api_reset_btn, 3, 5);
    connect(m_web_api_reset_btn, &QPushButton::clicked, this, [this]() {
        m_web_api_edit->setText(QStringLiteral("https://api.ynet-fun.xyz"));
    });

    // Opt-in toggle and live whitelist validation inside groupBoxNx2Online
    m_nx2_redirect_enabled = new QCheckBox(ui->groupBoxNx2Online);
    m_nx2_validation_lbl = new QLabel(ui->groupBoxNx2Online);
    m_nx2_validation_lbl->setWordWrap(true);
    m_nx2_validation_lbl->setStyleSheet(QStringLiteral("color: #94A3B8; font-size: 11px;"));
    ui->verticalLayoutNx2Online->insertWidget(0, m_nx2_redirect_enabled);
    ui->verticalLayoutNx2Online->addWidget(m_nx2_validation_lbl);

    connect(m_nx2_redirect_enabled, &QCheckBox::toggled, this,
            [this](bool) { ValidateNx2OnlineRedirect(); });
    connect(ui->edit_nx2_online_server, &QLineEdit::textChanged, this,
            [this](const QString&) { ValidateNx2OnlineRedirect(); });
    connect(ui->edit_nx2_online_hosts, &QLineEdit::textChanged, this,
            [this](const QString&) { ValidateNx2OnlineRedirect(); });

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

void ConfigureWeb::ValidateNx2OnlineRedirect() {
    if (!m_nx2_redirect_enabled || !m_nx2_validation_lbl) {
        return;
    }
    const bool enabled = m_nx2_redirect_enabled->isChecked();
    ui->edit_nx2_online_server->setEnabled(enabled);
    ui->edit_nx2_online_hosts->setEnabled(enabled);

    if (!enabled) {
        m_nx2_validation_lbl->setStyleSheet(QStringLiteral("color: #94A3B8; font-size: 11px;"));
        m_nx2_validation_lbl->setText(StormLang(
            QStringLiteral("Перенаправление онлайн-хостов отключено."),
            QStringLiteral("Online host redirection is disabled."),
            QStringLiteral("Umleitung von Online-Hosts ist deaktiviert."),
            QStringLiteral("La redirection des hotes en ligne est desactivee."),
            QStringLiteral("在线主机重定向已禁用。"),
            QStringLiteral("オンラインホストのリダイレクトは無効です。")));
        return;
    }

    const std::string server_str = ui->edit_nx2_online_server->text().trimmed().toStdString();
    const auto parsed_ip = Common::OnlineHostWhitelist::ParseOnlineServerIPv4(server_str);
    if (!parsed_ip.has_value()) {
        m_nx2_validation_lbl->setStyleSheet(
            QStringLiteral("color: #F87171; font-size: 11px; font-weight: 600;"));
        m_nx2_validation_lbl->setText(StormLang(
            QStringLiteral("Укажите корректный IPv4-адрес сервера (например 127.0.0.1 или 192.168.1.10)."),
            QStringLiteral("Enter a valid unicast IPv4 server address (for example 127.0.0.1 or 192.168.1.10)."),
            QStringLiteral("Geben Sie eine gueltige Unicast-IPv4-Serveradresse ein (z. B. 127.0.0.1)."),
            QStringLiteral("Indiquez une adresse IPv4 unicast valide (par exemple 127.0.0.1)."),
            QStringLiteral("请输入有效的单播 IPv4 服务器地址（例如 127.0.0.1 或 192.168.1.10）。"),
            QStringLiteral("有効なユニキャスト IPv4 サーバーアドレスを入力してください（例: 127.0.0.1）。")));
        return;
    }

    std::vector<std::string> rejected;
    const auto valid_hosts = Common::OnlineHostWhitelist::ParseOnlineHostWhitelist(
        ui->edit_nx2_online_hosts->text().toStdString(), &rejected);
    if (valid_hosts.empty()) {
        m_nx2_validation_lbl->setStyleSheet(
            QStringLiteral("color: #F87171; font-size: 11px; font-weight: 600;"));
        m_nx2_validation_lbl->setText(StormLang(
            QStringLiteral("Белый список не содержит допустимых доменов (пример: *.srv.nintendo.net; маска * запрещена)."),
            QStringLiteral("Whitelist has no valid domains (example: *.srv.nintendo.net; bare * is forbidden)."),
            QStringLiteral("Die Whitelist enthaelt keine gueltigen Domains (Beispiel: *.srv.nintendo.net; * ist verboten)."),
            QStringLiteral("La liste blanche ne contient aucun domaine valide (exemple : *.srv.nintendo.net ; * est interdit)."),
            QStringLiteral("白名单中没有有效域名（示例：*.srv.nintendo.net；禁止使用单独的 *）。"),
            QStringLiteral("ホワイトリストに有効なドメインがありません（例: *.srv.nintendo.net、単独の * は禁止）。")));
        return;
    }

    const QString ip_text = QStringLiteral("%1.%2.%3.%4")
                                .arg((*parsed_ip)[0])
                                .arg((*parsed_ip)[1])
                                .arg((*parsed_ip)[2])
                                .arg((*parsed_ip)[3]);

    if (!rejected.empty()) {
        m_nx2_validation_lbl->setStyleSheet(
            QStringLiteral("color: #FBBF24; font-size: 11px; font-weight: 600;"));
        m_nx2_validation_lbl->setText(
            StormLang(
                QStringLiteral("Активных правил белого списка: %1. Недопустимых масок (%2, например %3) не будет сохранено."),
                QStringLiteral("Active whitelist rules: %1. Invalid patterns (%2, for example %3) will be discarded."),
                QStringLiteral("Aktive Whitelist-Regeln: %1. Ungueltige Muster (%2, z. B. %3) werden verworfen."),
                QStringLiteral("Regles actives : %1. Les motifs invalides (%2, par exemple %3) seront ignores."),
                QStringLiteral("有效白名单规则：%1 条。无效掩码（%2 个，例如 %3）将被丢弃。"),
                QStringLiteral("有効なホワイトリスト規則: %1 件。無効なパターン（%2 件、例: %3）は除外されます。"))
                .arg(static_cast<int>(valid_hosts.size()))
                .arg(static_cast<int>(rejected.size()))
                .arg(QString::fromStdString(rejected.front())));
        return;
    }

    if (!Common::OnlineHostWhitelist::IsLocalOrPrivateIPv4(*parsed_ip)) {
        m_nx2_validation_lbl->setStyleSheet(
            QStringLiteral("color: #FBBF24; font-size: 11px; font-weight: 600;"));
        m_nx2_validation_lbl->setText(
            StormLang(
                QStringLiteral("Внешний IPv4 %1 (правил в белом списке: %2). Перенаправление ограничено указанными доменами."),
                QStringLiteral("External IPv4 %1 (whitelist rules: %2). Redirection is restricted to listed domains."),
                QStringLiteral("Externe IPv4 %1 (Whitelist-Regeln: %2). Umleitung ist auf gelistete Domains beschraenkt."),
                QStringLiteral("IPv4 externe %1 (regles de liste blanche : %2). Redirection limitee aux domaines listes."),
                QStringLiteral("外部 IPv4 %1（白名单规则：%2 条）。重定向仅限于列出的域名。"),
                QStringLiteral("外部 IPv4 %1（ホワイトリスト規則: %2 件）。リダイレクトは指定ドメインに限定されます。"))
                .arg(ip_text)
                .arg(static_cast<int>(valid_hosts.size())));
        return;
    }

    m_nx2_validation_lbl->setStyleSheet(
        QStringLiteral("color: #34D399; font-size: 11px; font-weight: 600;"));
    m_nx2_validation_lbl->setText(
        StormLang(
            QStringLiteral("Локальный сервер %1 (правил в белом списке: %2)."),
            QStringLiteral("Local/LAN server %1 (whitelist rules: %2)."),
            QStringLiteral("Lokaler/LAN-Server %1 (Whitelist-Regeln: %2)."),
            QStringLiteral("Serveur local/LAN %1 (regles de liste blanche : %2)."),
            QStringLiteral("本地/局域网服务器 %1（白名单规则：%2 条）。"),
            QStringLiteral("ローカル/LAN サーバー %1（ホワイトリスト規則: %2 件）。"))
            .arg(ip_text)
            .arg(static_cast<int>(valid_hosts.size())));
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
    StormNetwork::ClearCaches();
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

    QString api_host = m_web_api_edit ? m_web_api_edit->text().trimmed()
                                      : QStringLiteral("api.ynet-fun.xyz");
    if (api_host.startsWith(QStringLiteral("https://"), Qt::CaseInsensitive)) {
        api_host = api_host.mid(8);
    } else if (api_host.startsWith(QStringLiteral("http://"), Qt::CaseInsensitive)) {
        api_host = api_host.mid(7);
    }
    const int slash_pos = api_host.indexOf(QLatin1Char('/'));
    if (slash_pos != -1) {
        api_host = api_host.left(slash_pos);
    }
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
        StormLang(QStringLiteral("Сервер Nintendo Switch 2 Online / NPLN (белый список хостов)"),
                  QStringLiteral("Nintendo Switch 2 Online / NPLN server (host whitelist)"),
                  QStringLiteral("Switch 2 Online / NPLN-Server (Host-Whitelist)"),
                  QStringLiteral("Serveur Switch 2 Online / NPLN (liste blanche)"),
                  QStringLiteral("Switch 2 Online / NPLN 服务器（主机白名单）"),
                  QStringLiteral("Switch 2 Online / NPLN サーバー（ホストホワイトリスト）")));
    if (m_nx2_redirect_enabled) {
        m_nx2_redirect_enabled->setText(StormLang(
            QStringLiteral("Разрешить перенаправление онлайн-хостов из белого списка"),
            QStringLiteral("Enable online host redirection from whitelist"),
            QStringLiteral("Umleitung von Online-Hosts ueber Whitelist aktivieren"),
            QStringLiteral("Activer la redirection des hotes en ligne par liste blanche"),
            QStringLiteral("启用基于白名单的在线主机重定向"),
            QStringLiteral("ホワイトリストによるオンラインホストのリダイレクトを有効化")));
    }
    ui->label_nx2_server->setText(
        StormLang(QStringLiteral("Сервер IPv4 (хост-заглушка):"),
                  QStringLiteral("Server IPv4 (stub host):"),
                  QStringLiteral("Server-IPv4 (Ersatz-Host):"),
                  QStringLiteral("IPv4 du serveur (hote local) :"),
                  QStringLiteral("服务器 IPv4（替代主机）："),
                  QStringLiteral("サーバー IPv4（代替ホスト）:")));
    ui->label_nx2_hosts->setText(
        StormLang(QStringLiteral("Белый список хостов:"),
                  QStringLiteral("Host whitelist:"),
                  QStringLiteral("Host-Whitelist:"),
                  QStringLiteral("Liste blanche d'hotes :"),
                  QStringLiteral("主机白名单："),
                  QStringLiteral("ホストホワイトリスト:")));
    ui->label_nx2_info->setText(
        StormLang(QStringLiteral("Перенаправляет только проверенные домены Switch 2 NPLN и сетевых тестов (например *.srv.nintendo.net) на указанный IPv4-сервер. Маска * и переменные окружения запрещены."),
                  QStringLiteral("Redirects only validated Switch 2 NPLN and playtest domains (for example *.srv.nintendo.net) to the configured IPv4 server. Bare * masks and environment overrides are rejected."),
                  QStringLiteral("Leitet nur gepruefte Switch 2 NPLN-Domains (z. B. *.srv.nintendo.net) an den IPv4-Server um. Masken wie * und Umgebungsvariablen sind gesperrt."),
                  QStringLiteral("Redirige uniquement les domaines Switch 2 NPLN valides (par exemple *.srv.nintendo.net) vers le serveur IPv4. Le masque * et les variables d'environnement sont rejetes."),
                  QStringLiteral("仅将经过验证的 Switch 2 NPLN 域名（例如 *.srv.nintendo.net）重定向到指定的 IPv4 服务器。禁止单独的 * 掩码和环境变量覆盖。"),
                  QStringLiteral("検証済みの Switch 2 NPLN ドメイン（例: *.srv.nintendo.net）のみを指定 IPv4 サーバーへ転送します。単独の * マスクと環境変数による上書きは無効です。")));
    ValidateNx2OnlineRedirect();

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
    if (m_nx2_redirect_enabled) {
        const QSignalBlocker blocker(m_nx2_redirect_enabled);
        m_nx2_redirect_enabled->setChecked(Settings::values.nx2_online_redirect_enabled.GetValue());
    }
    ui->edit_nx2_online_server->setText(QString::fromStdString(Settings::values.nx2_online_server.GetValue()));
    ui->edit_nx2_online_hosts->setText(QString::fromStdString(Settings::values.nx2_online_hosts.GetValue()));
    ValidateNx2OnlineRedirect();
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
    const std::string raw_server = ui->edit_nx2_online_server->text().trimmed().toStdString();
    const auto parsed_ip = Common::OnlineHostWhitelist::ParseOnlineServerIPv4(raw_server);
    const std::string sanitized_hosts =
        Common::OnlineHostWhitelist::SanitizeOnlineHostWhitelist(
            ui->edit_nx2_online_hosts->text().toStdString());
    const bool want_redirect = m_nx2_redirect_enabled && m_nx2_redirect_enabled->isChecked();

    Settings::values.nx2_online_server = parsed_ip.has_value() ? raw_server : std::string{};
    Settings::values.nx2_online_hosts = sanitized_hosts;
    Settings::values.nx2_online_redirect_enabled =
        want_redirect && parsed_ip.has_value() && !sanitized_hosts.empty();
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
    ui->groupBoxNx2Online->setEnabled(enabled);
}
