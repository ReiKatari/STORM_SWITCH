#include "storm_switch/common/storm_theme.h"
#include "storm_switch/common/storm_design_engine.h"
// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "online_tools_dialog.h"

#include <algorithm>
#include <array>
#include <filesystem>
#include <tuple>
#include <QApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFrame>
#include <QGraphicsDropShadowEffect>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QListWidget>
#include <QListWidgetItem>
#include <QMessageBox>
#include <QMetaObject>
#include <QNetworkAccessManager>
#include "storm_switch/common/storm_network_manager.h"
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QStyle>
#include <QVBoxLayout>
#include <quazip.h>
#include <quazipfile.h>

#include "common/fs/fs.h"
#include "common/fs/path_util.h"
#include "common/logging.h"
#include "core/core.h"
#include "core/crypto/key_manager.h"
#include "core/file_sys/vfs/vfs.h"
#include "frontend_common/content_manager.h"
#include "qt_common/abstract/frontend.h"
#include "qt_common/qt_common.h"
#include "qt_common/util/content.h"
#include "storm_switch/configuration/storm_ui_structure_helper.h"

namespace {

class ToolItemWidget : public QWidget {
public:
    ToolItemWidget(const ReleaseAsset& asset, OnlineToolType type, QWidget* parent = nullptr)
        : QWidget(parent) {
        auto* main_layout = new QHBoxLayout(this);
        main_layout->setContentsMargins(4, 3, 4, 3);

        m_frame = new QFrame(this);
        m_frame->setObjectName(QStringLiteral("CardFrame"));
        auto* card_layout = new QHBoxLayout(m_frame);
        card_layout->setContentsMargins(14, 8, 14, 8);
        card_layout->setSpacing(14);

        // Icon
        auto* icon_label = new QLabel(m_frame);
        icon_label->setText(type == OnlineToolType::Firmware ? QStringLiteral("FW") : QStringLiteral("KEY"));
        icon_label->setStyleSheet(QStringLiteral("font-size: 24px; background: transparent;"));
        card_layout->addWidget(icon_label);

        // Texts
        auto* text_layout = new QVBoxLayout();
        text_layout->setContentsMargins(0, 0, 0, 0);
        text_layout->setSpacing(4);

        m_title_label = new QLabel(asset.display_title, m_frame);
        text_layout->addWidget(m_title_label);

        m_sub_label = new QLabel(
            QObject::tr("Файл: %1 • Размер: %2").arg(asset.name, asset.display_size), m_frame);
        text_layout->addWidget(m_sub_label);

        card_layout->addLayout(text_layout, 1);

        // Recommended Badge
        if (asset.is_recommended) {
            auto* badge = new QLabel(tr("РЕКОМЕНДУЕТСЯ"), m_frame);
            const auto otd_pal = StormTheme::GetThemePalette();
            const QColor otd_acc(otd_pal.accent);
            badge->setStyleSheet(QStringLiteral(
                "background-color: rgba(%1, %2, %3, 0.16); "
                "border: 1px solid %4; "
                "border-radius: 10px; "
                "color: %4; "
                ""
                "font-size: 11px; "
                "font-weight: bold; "
                "padding: 4px 10px;").arg(otd_acc.red()).arg(otd_acc.green()).arg(otd_acc.blue()).arg(otd_pal.accent));
            card_layout->addWidget(badge);
        }

        m_selected_badge = new QLabel(tr("[OK] ВЫБРАНО"), m_frame);
        const auto otd_pal = StormTheme::GetThemePalette();
        const QString sel_fg = StormTheme::ContrastTextForHex(otd_pal.accent);
        m_selected_badge->setStyleSheet(QStringLiteral(
            "background: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 %1, stop:1 %2); "
            "color: %3; "
            "font-size: 11px; "
            "font-weight: bold; "
            "border-radius: 10px; "
            "padding: 4px 10px;").arg(otd_pal.accent, QColor(otd_pal.accent).darker(120).name(), sel_fg));
        m_selected_badge->setVisible(false);
        card_layout->addWidget(m_selected_badge);

        main_layout->addWidget(m_frame);
        SetSelected(false);
    }

    void SetSelected(bool selected) {
        m_is_selected = selected;
        if (m_is_selected) {
            const auto otd_pal = StormTheme::GetThemePalette();
            m_frame->setStyleSheet(QStringLiteral(
                "QFrame#CardFrame {"
                "    background: qlineargradient(x1:0, y1:0, x2:1, y2:1, stop:0 %1, stop:1 %2);"
                "    border: 2px solid %3;"
                "    border-radius: 8px;"
                "}").arg(otd_pal.surface, otd_pal.bg, otd_pal.accent));
            m_title_label->setStyleSheet(QStringLiteral(
                "font-size: 14px; font-weight: bold; color: %1; background: transparent;").arg(otd_pal.textPrimary));
            m_sub_label->setStyleSheet(QStringLiteral(
                "font-size: 11px; color: %1; background: transparent;").arg(otd_pal.is_light ? otd_pal.accentHover : otd_pal.accent));
            m_selected_badge->setVisible(true);
        } else {
            const auto otd_pal = StormTheme::GetThemePalette();
            m_frame->setStyleSheet(QStringLiteral(
                "QFrame#CardFrame {"
                "    background: %1;"
                "    border: 1px solid %2;"
                "    border-radius: 8px;"
                "}").arg(otd_pal.card, otd_pal.border));
            m_title_label->setStyleSheet(QStringLiteral(
                "font-size: 14px; font-weight: 500; color: %1; background: transparent;").arg(otd_pal.textPrimary));
            m_sub_label->setStyleSheet(QStringLiteral(
                "font-size: 11px; color: %1; background: transparent;").arg(otd_pal.textSecondary));
            m_selected_badge->setVisible(false);
        }
    }

private:
    QFrame* m_frame{nullptr};
    QLabel* m_title_label{nullptr};
    QLabel* m_sub_label{nullptr};
    QLabel* m_selected_badge{nullptr};
    bool m_is_selected{false};
};

} // anonymous namespace

OnlineToolsDialog::OnlineToolsDialog(QWidget* parent, Core::System& system, OnlineToolType type)
    : QDialog(parent), m_system(system), m_type(type) {
    m_nam = StormNetwork::SharedManager();
    SetupUI();
    PopulateFallbackCatalog();
    UpdateListView();
    RefreshCatalog();
    StormUI::StructureEngine::ModernizeForm(this);
    StormUI::StructureEngine::InstallEscDismiss(this);
}

OnlineToolsDialog::~OnlineToolsDialog() {
    m_cancel_install.store(true);
    if (m_install_thread.joinable()) {
        m_install_thread.request_stop();
        m_install_thread.join();
    }
    if (m_current_reply) {
        m_current_reply->abort();
        m_current_reply->deleteLater();
        m_current_reply = nullptr;
    }
    if (m_file && m_file->isOpen()) {
        m_file->close();
    }
}

void OnlineToolsDialog::SetupUI() {
    resize(1040, 680);
    setMinimumSize(820, 540);
    setWindowTitle(m_type == OnlineToolType::Firmware
                       ? tr("STORM SWITCH - Онлайн-установка прошивки")
                       : tr("STORM SWITCH - Онлайн-установка ключей"));

    setProperty("_stormDialogThemed", true);
    const StormTheme::Palette pal = StormTheme::GetThemePalette();
    setStyleSheet(StormDesign::BuildDialogStylesheet(pal) + QStringLiteral(
        "QListWidget { background-color: %1; border: 1px solid %2; border-radius: 8px; outline: none; padding: 4px; color: %3; }"
        "QListWidget::item { background: transparent; border: none; margin: 2px 0px; }"
        "QProgressBar { background-color: %1; border: 1px solid %2; border-radius: 6px; height: 22px; text-align: center; color: %3; font-weight: bold; font-size: 11px; }"
        "QProgressBar::chunk { background-color: %4; border-radius: 5px; }"
        "QPushButton#HeroButton { background-color: %4; border: 1px solid %4; border-radius: 7px; color: %5; font-weight: bold; font-size: 13px; padding: 6px 18px; min-height: 24px; }"
        "QPushButton#HeroButton:hover { background-color: %6; border: 1px solid %6; color: %8; }"
        "QPushButton#HeroButton:pressed { background-color: %4; border: 1px solid %4; padding: 7px 18px 5px 18px; color: %5; }"
        "QPushButton#HeroButton:focus { border: 1.5px solid %5; outline: none; }"
        "QPushButton#HeroButton:disabled { background: %1; border: 1px solid %2; color: %7; }"
    ).arg(
        pal.card, pal.border, pal.textPrimary, pal.accent,
        StormTheme::ContrastTextForHex(pal.accent),
        pal.accentHover, pal.textSecondary,
        StormTheme::ContrastTextForHex(pal.accentHover)
    ));

    auto* main_layout = new QVBoxLayout(this);
    main_layout->setContentsMargins(20, 18, 20, 18);
    main_layout->setSpacing(14);

    // Header Card
    auto* header_frame = new QFrame(this);
    header_frame->setStyleSheet(QStringLiteral("background: %1; border: 1px solid %2; border-radius: 10px; padding: 10px;").arg(pal.card, pal.border));
    auto* header_layout = new QHBoxLayout(header_frame);
    header_layout->setContentsMargins(12, 8, 12, 8);
    header_layout->setSpacing(14);

    m_header_icon = new QLabel(header_frame);
    m_header_icon->setText(m_type == OnlineToolType::Firmware ? QStringLiteral("FW") : QStringLiteral("KEY"));
    m_header_icon->setStyleSheet(QStringLiteral("font-size: 34px;"));
    header_layout->addWidget(m_header_icon);

    auto* header_text_layout = new QVBoxLayout();
    header_text_layout->setSpacing(3);

    m_header_title = new QLabel(m_type == OnlineToolType::Firmware
                                    ? tr("Онлайн-установка прошивки Nintendo Switch")
                                    : tr("Онлайн-установка ключей дешифрования"),
                                header_frame);
    m_header_title->setStyleSheet(
        QStringLiteral("font-size: 16px; font-weight: bold; color: %1;").arg(StormTheme::GetThemePalette().accent));
    header_text_layout->addWidget(m_header_title);

    m_header_desc = new QLabel(
        m_type == OnlineToolType::Firmware
            ? tr("Выберите версию прошивки для автоматической загрузки и установки в System NAND без сохранения архива на диск.")
            : tr("Выберите версию ключей (prod.keys и title.keys) для загрузки и распаковки в каталог keys с мгновенной активацией."),
        header_frame);
    m_header_desc->setWordWrap(true);
    m_header_desc->setStyleSheet(QStringLiteral("font-size: 11px; color: %1;").arg(pal.textSecondary));
    header_text_layout->addWidget(m_header_desc);

    header_layout->addLayout(header_text_layout, 1);
    main_layout->addWidget(header_frame);

    // List of Releases
    m_list_widget = new QListWidget(this);
    m_list_widget->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    connect(m_list_widget, &QListWidget::itemSelectionChanged, this,
            &OnlineToolsDialog::OnItemSelectionChanged);
    main_layout->addWidget(m_list_widget, 1);

    // Progress Section
    auto* progress_layout = new QVBoxLayout();
    progress_layout->setSpacing(6);

    m_status_label = new QLabel(tr("Готово к установке. Выберите версию из списка выше."), this);
    m_status_label->setStyleSheet(QStringLiteral("font-size: 12px; color: %1;"));
    progress_layout->addWidget(m_status_label);

    m_progress_bar = new QProgressBar(this);
    m_progress_bar->setRange(0, 100);
    m_progress_bar->setValue(0);
    m_progress_bar->setTextVisible(true);
    m_progress_bar->setVisible(false);
    progress_layout->addWidget(m_progress_bar);

    main_layout->addLayout(progress_layout);

    // Bottom Action Buttons
    auto* btn_layout = new QHBoxLayout();
    btn_layout->setSpacing(10);

    m_btn_refresh = new QPushButton(tr("Обновить список"), this);
    connect(m_btn_refresh, &QPushButton::clicked, this, &OnlineToolsDialog::RefreshCatalog);
    btn_layout->addWidget(m_btn_refresh);

    btn_layout->addStretch();

    m_btn_cancel = new QPushButton(tr("Отмена"), this);
    connect(m_btn_cancel, &QPushButton::clicked, this, &OnlineToolsDialog::CancelOperation);
    btn_layout->addWidget(m_btn_cancel);

    m_btn_install = new QPushButton(m_type == OnlineToolType::Firmware
                                        ? tr("Скачать и установить прошивку")
                                        : tr("Скачать и установить ключи"),
                                    this);
    m_btn_install->setObjectName(QStringLiteral("HeroButton"));
    connect(m_btn_install, &QPushButton::clicked, this, &OnlineToolsDialog::StartDownload);
    btn_layout->addWidget(m_btn_install);

    main_layout->addLayout(btn_layout);

    connect(this, &OnlineToolsDialog::InstallationCompleted, this,
            &OnlineToolsDialog::HandleInstallationCompleted);
}

void OnlineToolsDialog::PopulateFallbackCatalog() {
    m_assets.clear();

    if (m_type == OnlineToolType::Firmware) {
        const std::vector<std::pair<QString, qint64>> default_firmwares = {
            {QStringLiteral("20.0.1"), 356052129},
            {QStringLiteral("20.0.0"), 356051105},
            {QStringLiteral("19.0.1.Rebootless.Update"), 338087260},
            {QStringLiteral("19.0.1"), 338082652},
            {QStringLiteral("19.0.0"), 338076508},
        };

        for (const auto& [ver, sz] : default_firmwares) {
            ReleaseAsset asset;
            asset.version = ver;
            asset.name = ver + QStringLiteral(".zip");
            asset.size = sz;
            asset.download_url =
                QStringLiteral("https://github.com/ReiKatari/STORM_SWITCH_TOOLS/releases/download/STORM_SWITCH_TOOLS_FIRMWARES/") +
                asset.name;
            asset.display_title = tr("Прошивка %1").arg(ver);
            asset.display_size = FormatBytes(sz);
            m_assets.push_back(asset);
        }
    } else {
        const std::vector<std::pair<QString, qint64>> default_keys = {
            {QStringLiteral("23.5.0"), 12177}, {QStringLiteral("23.0.0"), 12177},
            {QStringLiteral("22.5.0"), 7423},
            {QStringLiteral("22.1.0"), 7407},  {QStringLiteral("22.0.0"), 7407},
            {QStringLiteral("21.2.0"), 11343}, {QStringLiteral("21.1.0"), 11343},
            {QStringLiteral("21.0.1"), 11343}, {QStringLiteral("21.0.0"), 11343},
            {QStringLiteral("20.5.0"), 6976},  {QStringLiteral("20.4.0"), 6976},
            {QStringLiteral("20.3.0"), 6130},  {QStringLiteral("20.2.0"), 6130},
            {QStringLiteral("20.1.5"), 6130},  {QStringLiteral("20.1.1"), 6130},
            {QStringLiteral("20.1.0"), 6130},  {QStringLiteral("20.0.1"), 6130},
            {QStringLiteral("20.0.0"), 6123},  {QStringLiteral("19.0.1"), 8149},
        };

        for (const auto& [ver, sz] : default_keys) {
            ReleaseAsset asset;
            asset.version = ver;
            asset.name = ver + QStringLiteral(".zip");
            asset.size = sz;
            asset.download_url =
                QStringLiteral("https://github.com/ReiKatari/STORM_SWITCH_TOOLS/releases/download/STORM_SWITCH_TOOLS_KEYS/") +
                asset.name;
            asset.display_title = tr("Ключи дешифрования %1").arg(ver);
            asset.display_size = FormatBytes(sz);
            m_assets.push_back(asset);
        }
    }

    // Sort descending by version
    std::sort(m_assets.begin(), m_assets.end(), [](const ReleaseAsset& a, const ReleaseAsset& b) {
        return CompareVersions(a.version, b.version) > 0;
    });

    if (!m_assets.empty()) {
        m_assets.front().is_recommended = true;
    }
}

void OnlineToolsDialog::UpdateListView() {
    m_list_widget->clear();

    for (size_t i = 0; i < m_assets.size(); ++i) {
        const auto& asset = m_assets[i];
        auto* item = new QListWidgetItem(m_list_widget);
        auto* widget = new ToolItemWidget(asset, m_type, m_list_widget);
        widget->SetSelected(i == 0);
        item->setSizeHint(QSize(0, 78));
        item->setData(Qt::UserRole, asset.version);
        m_list_widget->addItem(item);
        m_list_widget->setItemWidget(item, widget);
    }

    if (m_list_widget->count() > 0) {
        m_list_widget->setCurrentRow(0);
    }
}

void OnlineToolsDialog::RefreshCatalog() {
    m_btn_refresh->setEnabled(false);
    m_status_label->setText(tr("Проверка обновлений каталога в GitHub..."));

    const QString tag_name = (m_type == OnlineToolType::Firmware)
                                 ? QStringLiteral("STORM_SWITCH_TOOLS_FIRMWARES")
                                 : QStringLiteral("STORM_SWITCH_TOOLS_KEYS");

    const QUrl api_url(QStringLiteral("https://api.github.com/repos/ReiKatari/STORM_SWITCH_TOOLS/releases/tags/%1").arg(tag_name));

    QNetworkRequest request(api_url);
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("STORM_SWITCH"));
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);

    auto* reply = m_nam->get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        reply->deleteLater();
        m_btn_refresh->setEnabled(true);

        if (reply->error() != QNetworkReply::NoError) {
            LOG_WARNING(Frontend, "GitHub API query error: {}", reply->errorString().toStdString());
            m_status_label->setText(tr("Используется встроенный каталог (GitHub API недоступен)."));
            return;
        }

        const QByteArray response_data = reply->readAll();
        QJsonParseError parse_error{};
        const QJsonDocument doc = QJsonDocument::fromJson(response_data, &parse_error);
        if (parse_error.error != QJsonParseError::NoError || !doc.isObject()) {
            LOG_WARNING(Frontend, "Failed to parse GitHub API JSON response");
            return;
        }

        const QJsonObject root = doc.object();
        const QJsonArray assets_array = root.value(QStringLiteral("assets")).toArray();
        if (assets_array.isEmpty()) {
            return;
        }

        std::vector<ReleaseAsset> new_assets;
        for (const auto& asset_val : assets_array) {
            const QJsonObject asset_obj = asset_val.toObject();
            const QString name = asset_obj.value(QStringLiteral("name")).toString();
            if (!name.endsWith(QStringLiteral(".zip"), Qt::CaseInsensitive)) {
                continue;
            }

            QString ver = name;
            ver.chop(4);

            ReleaseAsset asset;
            asset.version = ver;
            asset.name = name;
            asset.size = asset_obj.value(QStringLiteral("size")).toVariant().toLongLong();
            asset.download_url = asset_obj.value(QStringLiteral("browser_download_url")).toString();
            asset.display_title = (m_type == OnlineToolType::Firmware)
                                      ? tr("Прошивка %1").arg(ver)
                                      : tr("Ключи дешифрования %1").arg(ver);
            asset.display_size = FormatBytes(asset.size);
            new_assets.push_back(asset);
        }

        if (!new_assets.empty()) {
            std::sort(new_assets.begin(), new_assets.end(),
                      [](const ReleaseAsset& a, const ReleaseAsset& b) {
                          return CompareVersions(a.version, b.version) > 0;
                      });
            new_assets.front().is_recommended = true;

            m_assets = std::move(new_assets);
            UpdateListView();
            m_status_label->setText(tr("Каталог успешно обновлён из репозитория."));
        }
    });
}

void OnlineToolsDialog::OnItemSelectionChanged() {
    const int row = m_list_widget->currentRow();
    for (int i = 0; i < m_list_widget->count(); ++i) {
        auto* item = m_list_widget->item(i);
        auto* widget = static_cast<ToolItemWidget*>(m_list_widget->itemWidget(item));
        if (widget) {
            widget->SetSelected(i == row);
        }
    }
    if (row >= 0 && row < static_cast<int>(m_assets.size())) {
        m_selected_asset = m_assets[row];
        m_btn_install->setEnabled(!m_is_downloading && !m_is_installing);
        if (!m_is_downloading && !m_is_installing) {
            m_status_label->setText(
                tr("Выбрана: %1 (%2)").arg(m_selected_asset.display_title, m_selected_asset.display_size));
        }
    }
}

void OnlineToolsDialog::StartDownload() {
    const int row = m_list_widget->currentRow();
    if (row < 0 || row >= static_cast<int>(m_assets.size())) {
        return;
    }
    m_selected_asset = m_assets[row];

    namespace fs = std::filesystem;
    const fs::path download_dir = fs::temp_directory_path() / "storm_eden" / "online_downloads";
    std::error_code ec;
    fs::create_directories(download_dir, ec);

    const QByteArray key_hash = QCryptographicHash::hash(
        (m_selected_asset.download_url + QLatin1Char('|') + m_selected_asset.version).toUtf8(),
        QCryptographicHash::Sha256).toHex().left(16);
    const QString prefix = (m_type == OnlineToolType::Firmware)
                               ? QStringLiteral("firmware_")
                               : QStringLiteral("keys_");
    const QString filename = prefix + QString::fromLatin1(key_hash) + QStringLiteral(".zip.part");
    const fs::path part_path = download_dir / Common::FS::ToU8String(filename.toUtf8().toStdString());
    m_temp_file_path = QString::fromStdString(Common::FS::PathToUTF8String(part_path));
    m_meta_file_path = m_temp_file_path + QStringLiteral(".meta");

    m_file = std::make_unique<QFile>(m_temp_file_path);
    qint64 existing_size = 0;
    if (m_file->exists()) {
        existing_size = m_file->size();
    }

    QByteArray saved_etag;
    QByteArray saved_last_modified;
    if (existing_size > 0) {
        QFile meta_file(m_meta_file_path);
        if (meta_file.open(QIODevice::ReadOnly)) {
            const QJsonObject meta_obj = QJsonDocument::fromJson(meta_file.readAll()).object();
            if (meta_obj.value(QStringLiteral("url")).toString() == m_selected_asset.download_url) {
                saved_etag = meta_obj.value(QStringLiteral("etag")).toString().toUtf8();
                saved_last_modified = meta_obj.value(QStringLiteral("last_modified")).toString().toUtf8();
            }
        }
    }

    QNetworkRequest request(QUrl(m_selected_asset.download_url));
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("STORM_SWITCH-Installer"));
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);

    // Support resume only when we have a saved validator (ETag/Last-Modified) to send in If-Range
    if (existing_size > 0 && m_selected_asset.size > 0 && existing_size < m_selected_asset.size &&
        (!saved_etag.isEmpty() || !saved_last_modified.isEmpty())) {
        request.setRawHeader(QByteArrayLiteral("Range"),
                             QStringLiteral("bytes=%1-").arg(existing_size).toUtf8());
        request.setRawHeader(QByteArrayLiteral("If-Range"),
                             !saved_etag.isEmpty() ? saved_etag : saved_last_modified);
        m_downloaded_offset = existing_size;
    } else {
        m_downloaded_offset = 0;
    }

    m_is_downloading = true;
    m_btn_install->setEnabled(false);
    m_btn_refresh->setEnabled(false);
    m_list_widget->setEnabled(false);
    m_progress_bar->setVisible(true);
    m_progress_bar->setValue(0);
    m_status_label->setText(tr("Подключение к серверу..."));

    m_speed_timer.start();
    m_last_bytes_measured = 0;
    m_last_time_measured = 0;
    m_current_speed_mbps = 0.0;

    m_current_reply = m_nam->get(request);

    connect(m_current_reply, &QNetworkReply::readyRead, this,
            &OnlineToolsDialog::OnDownloadReadyRead);
    connect(m_current_reply, &QNetworkReply::downloadProgress, this,
            &OnlineToolsDialog::OnDownloadProgress);
    connect(m_current_reply, &QNetworkReply::finished, this,
            &OnlineToolsDialog::OnDownloadFinished);
}

void OnlineToolsDialog::OnDownloadReadyRead() {
    if (!m_current_reply || !m_file) {
        return;
    }

    if (!m_file->isOpen()) {
        const auto status_code =
            m_current_reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();

        // Persist ETag / Last-Modified validator for safe If-Range resume on retry
        const QByteArray resp_etag = m_current_reply->rawHeader(QByteArrayLiteral("ETag")).trimmed();
        const QByteArray resp_lm = m_current_reply->rawHeader(QByteArrayLiteral("Last-Modified")).trimmed();
        if (!resp_etag.isEmpty() || !resp_lm.isEmpty()) {
            QFile meta_file(m_meta_file_path);
            if (meta_file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                QJsonObject meta_obj;
                meta_obj[QStringLiteral("url")] = m_selected_asset.download_url;
                meta_obj[QStringLiteral("version")] = m_selected_asset.version;
                if (!resp_etag.isEmpty()) meta_obj[QStringLiteral("etag")] = QString::fromUtf8(resp_etag);
                if (!resp_lm.isEmpty()) meta_obj[QStringLiteral("last_modified")] = QString::fromUtf8(resp_lm);
                meta_file.write(QJsonDocument(meta_obj).toJson(QJsonDocument::Compact));
            }
        }

        // If HTTP 206 Partial Content was returned and we requested a resume offset, append; otherwise truncate
        const bool can_append = (status_code == 206 && m_downloaded_offset > 0);
        const auto open_mode = can_append
                                   ? (QIODevice::WriteOnly | QIODevice::Append)
                                   : (QIODevice::WriteOnly | QIODevice::Truncate);

        if (!can_append) {
            m_downloaded_offset = 0;
        }

        if (!m_file->open(open_mode)) {
            LOG_ERROR(Frontend, "Failed to open temporary file {} for writing",
                      m_temp_file_path.toUtf8().toStdString());
            CancelOperation();
            QMessageBox::critical(this, tr("Ошибка записи"),
                                  tr("Не удалось открыть временный файл для записи."));
            return;
        }
    }

    const QByteArray chunk = m_current_reply->readAll();
    if (!chunk.isEmpty() && m_file->write(chunk) != chunk.size()) {
        LOG_ERROR(Frontend, "Failed to write downloaded chunk to {}", m_temp_file_path.toUtf8().toStdString());
        CancelOperation();
        QMessageBox::critical(this, tr("Ошибка записи"),
                              tr("Ошибка записи во временный файл."));
    }
}

void OnlineToolsDialog::OnDownloadProgress(qint64 bytesReceived, qint64 bytesTotal) {
    const qint64 total_current = m_downloaded_offset + bytesReceived;
    const qint64 total_expected =
        (bytesTotal > 0) ? (m_downloaded_offset + bytesTotal) : m_selected_asset.size;

    // Measure speed every 400ms
    const qint64 elapsed = m_speed_timer.elapsed();
    if (elapsed - m_last_time_measured >= 400) {
        const qint64 bytes_diff = total_current - m_last_bytes_measured;
        const double time_sec = (elapsed - m_last_time_measured) / 1000.0;
        if (time_sec > 0.0) {
            m_current_speed_mbps = (bytes_diff / (1024.0 * 1024.0)) / time_sec;
        }
        m_last_bytes_measured = total_current;
        m_last_time_measured = elapsed;
    }

    if (total_expected > 0) {
        const int percent = static_cast<int>((total_current * 100) / total_expected);
        m_progress_bar->setValue((std::min)(100, percent));

        QString speed_str = (m_current_speed_mbps > 0.0)
                                ? tr(" • %1 МБ/с").arg(QString::number(m_current_speed_mbps, 'f', 1))
                                : QString();

        QString eta_str;
        if (m_current_speed_mbps > 0.05 && total_current < total_expected) {
            const double remaining_mb = (total_expected - total_current) / (1024.0 * 1024.0);
            const int eta_sec = static_cast<int>(remaining_mb / m_current_speed_mbps);
            if (eta_sec < 60) {
                eta_str = tr(" • ~%1 сек").arg(eta_sec);
            } else {
                eta_str = tr(" • ~%1 мин %2 сек").arg(eta_sec / 60).arg(eta_sec % 60);
            }
        }

        m_status_label->setText(
            tr("Загрузка: %1 из %2 (%3%)%4%5")
                .arg(FormatBytes(total_current), FormatBytes(total_expected),
                     QString::number(percent), speed_str, eta_str));
    }
}

void OnlineToolsDialog::OnDownloadFinished() {
    if (!m_current_reply) {
        return;
    }

    const auto error = m_current_reply->error();
    m_current_reply->deleteLater();
    m_current_reply = nullptr;

    if (m_file && m_file->isOpen()) {
        m_file->close();
    }

    if (error != QNetworkReply::NoError) {
        m_is_downloading = false;
        m_btn_install->setEnabled(true);
        m_btn_refresh->setEnabled(true);
        m_list_widget->setEnabled(true);
        m_status_label->setText(tr("Ошибка загрузки. Попробуйте снова или выберите другую версию."));
        return;
    }

    m_is_downloading = false;
    m_is_installing = true;
    m_progress_bar->setValue(0);
    m_status_label->setText(tr("Распаковка и установка компонентов..."));

    ProcessInstallation();
}

void OnlineToolsDialog::ProcessInstallation() {
    if (m_install_thread.joinable()) {
        m_install_thread.request_stop();
        m_install_thread.join();
    }
    m_cancel_install.store(false);

    const QString zip_path_q = m_temp_file_path;
    const QString meta_path_q = m_meta_file_path;
    const OnlineToolType tool_type = m_type;
    QPointer<OnlineToolsDialog> safe_this(this);

    m_install_thread = std::jthread([safe_this, zip_path_q, meta_path_q, tool_type](std::stop_token st) {
        namespace fs = std::filesystem;
        auto is_canceled = [&]() -> bool {
            return st.stop_requested() || !safe_this || safe_this->m_cancel_install.load();
        };
        auto report_progress = [&](int pct, const QString& status) {
            if (!safe_this) return;
            QMetaObject::invokeMethod(safe_this.data(), [safe_this, pct, status]() {
                if (!safe_this) return;
                safe_this->m_progress_bar->setValue(std::clamp(pct, 0, 100));
                if (!status.isEmpty()) safe_this->m_status_label->setText(status);
            }, Qt::QueuedConnection);
        };
        auto finish_on_ui = [&](bool ok, const QString& msg, bool reload_keys, bool create_factories) {
            if (!safe_this) return;
            QMetaObject::invokeMethod(safe_this.data(), [safe_this, ok, msg, reload_keys, create_factories]() {
                if (!safe_this) return;
                if (ok) {
                    if (reload_keys) {
                        Core::Crypto::KeyManager::Instance().ReloadKeys();
                    }
                    if (create_factories && QtCommon::vfs) {
                        safe_this->m_system.GetFileSystemController().CreateFactories(*QtCommon::vfs);
                    }
                    if (reload_keys && !ContentManager::AreKeysPresent()) {
                        emit safe_this->InstallationCompleted(false, tr("Ключи скопированы, но prod.keys не прошли проверку."));
                        return;
                    }
                }
                emit safe_this->InstallationCompleted(ok, msg);
            }, Qt::QueuedConnection);
        };
        auto is_safe_entry = [](const fs::path& base_norm, const QString& entry_name, fs::path& out_dest) -> bool {
            if (entry_name.isEmpty() || entry_name.startsWith(QLatin1Char('/')) || entry_name.startsWith(QLatin1Char('\\'))) {
                return false;
            }
            const fs::path rel(entry_name.toStdU16String());
            if (rel.is_absolute() || rel.has_root_name() || rel.has_root_directory()) return false;
            for (const auto& c : rel) {
                if (c == "..") return false;
            }
            out_dest = (base_norm / rel).lexically_normal();
            auto b_it = base_norm.begin();
            auto d_it = out_dest.begin();
            for (; b_it != base_norm.end(); ++b_it, ++d_it) {
                if (b_it->empty() || *b_it == ".") continue;
                if (d_it == out_dest.end() || *b_it != *d_it) return false;
            }
            return true;
        };

        const fs::path zip_fs_path(zip_path_q.toStdU16String());
        const fs::path meta_fs_path(meta_path_q.toStdU16String());
        auto cleanup_archive = [&]() {
            std::error_code ec;
            fs::remove(zip_fs_path, ec);
            fs::remove(meta_fs_path, ec);
        };

        QuaZip zip(zip_path_q);
        if (!zip.open(QuaZip::mdUnzip)) {
            cleanup_archive();
            finish_on_ui(false, tool_type == OnlineToolType::Firmware
                                    ? tr("Ошибка открытия архива прошивки.")
                                    : tr("Ошибка открытия архива ключей."),
                         false, false);
            return;
        }
        const int total_entries = std::max(1, zip.getEntriesCount());

        if (tool_type == OnlineToolType::Firmware) {
            const fs::path tmp_fw = fs::temp_directory_path() / "storm_eden" / "firmware";
            std::error_code ec;
            fs::remove_all(tmp_fw, ec);
            if (!fs::create_directories(tmp_fw, ec)) {
                zip.close();
                cleanup_archive();
                finish_on_ui(false, tr("Не удалось создать временный каталог для прошивки."), false, false);
                return;
            }
            const fs::path base_norm = tmp_fw.lexically_normal();
            std::vector<fs::path> nca_files;
            int idx = 0;
            bool extract_ok = true;
            std::array<char, 65536> buf{};

            for (bool more = zip.goToFirstFile(); more; more = zip.goToNextFile()) {
                if (is_canceled()) { extract_ok = false; break; }
                const QString entry_name = zip.getCurrentFileName();
                fs::path dest_path;
                if (!is_safe_entry(base_norm, entry_name, dest_path)) {
                    extract_ok = false;
                    break;
                }
                if (entry_name.endsWith(QLatin1Char('/')) || entry_name.endsWith(QLatin1Char('\\'))) {
                    fs::create_directories(dest_path, ec);
                } else {
                    fs::create_directories(dest_path.parent_path(), ec);
                    QuaZipFile zf(&zip);
                    if (!zf.open(QIODevice::ReadOnly)) { extract_ok = false; break; }
                    QFile out_f(QString::fromStdString(Common::FS::PathToUTF8String(dest_path)));
                    if (!out_f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                        zf.close();
                        extract_ok = false;
                        break;
                    }
                    qint64 n = 0;
                    while ((n = zf.read(buf.data(), static_cast<qint64>(buf.size()))) > 0) {
                        if (is_canceled() || out_f.write(buf.data(), n) != n) {
                            extract_ok = false;
                            break;
                        }
                    }
                    zf.close();
                    out_f.close();
                    if (!extract_ok) break;
                    if (dest_path.extension() == ".nca") {
                        nca_files.push_back(dest_path);
                    }
                }
                ++idx;
                if ((idx % 8 == 0) || idx == total_entries) {
                    const int pct = (idx * 70) / total_entries;
                    report_progress(pct, tr("Распаковка прошивки: %1%...").arg(pct));
                }
            }
            zip.close();
            cleanup_archive();

            if (!extract_ok || nca_files.empty()) {
                fs::remove_all(tmp_fw, ec);
                finish_on_ui(false, is_canceled() ? tr("Установка отменена.") : tr("Ошибка распаковки архива прошивки."), false, false);
                return;
            }

            report_progress(72, tr("Копирование модулей прошивки в System NAND..."));
            const fs::path reg_dir = Common::FS::GetEdenPath(Common::FS::EdenPath::NANDDir) / "system" / "Contents" / "registered";
            fs::remove_all(reg_dir, ec);
            fs::create_directories(reg_dir, ec);

            bool copy_ok = true;
            for (size_t i = 0; i < nca_files.size(); ++i) {
                if (is_canceled()) { copy_ok = false; break; }
                const fs::path dst_nca = reg_dir / nca_files[i].filename();
                fs::copy_file(nca_files[i], dst_nca, fs::copy_options::overwrite_existing, ec);
                if (ec) { copy_ok = false; break; }
                if ((i % 8 == 0) || i + 1 == nca_files.size()) {
                    const int pct = 72 + static_cast<int>(((i + 1) * 28) / nca_files.size());
                    report_progress(pct, tr("Установка прошивки: %1 / %2...").arg(i + 1).arg(nca_files.size()));
                }
            }
            fs::remove_all(tmp_fw, ec);

            if (copy_ok) {
                report_progress(100, tr("Активация прошивки..."));
                finish_on_ui(true, tr("Прошивка успешно установлена в System NAND!"), false, true);
            } else {
                finish_on_ui(false, is_canceled() ? tr("Установка отменена.") : tr("Ошибка копирования файлов прошивки в System NAND."), false, false);
            }
        } else {
            const fs::path keys_dir = Common::FS::GetEdenPath(Common::FS::EdenPath::KeysDir);
            std::error_code ec;
            fs::create_directories(keys_dir, ec);
            const fs::path keys_norm = keys_dir.lexically_normal();

            bool prod_found = false;
            bool extract_ok = true;
            int idx = 0;
            std::array<char, 65536> buf{};

            for (bool more = zip.goToFirstFile(); more; more = zip.goToNextFile()) {
                if (is_canceled()) { extract_ok = false; break; }
                const QString entry_name = zip.getCurrentFileName();
                fs::path dummy_dest;
                if (!is_safe_entry(keys_norm, entry_name, dummy_dest)) {
                    extract_ok = false;
                    break;
                }
                const QString base = QFileInfo(entry_name).fileName();
                if (base == QStringLiteral("prod.keys") || base == QStringLiteral("title.keys") ||
                    base == QStringLiteral("key_retail.bin")) {
                    const fs::path dst = keys_dir / base.toStdU16String();
                    QuaZipFile zf(&zip);
                    if (!zf.open(QIODevice::ReadOnly)) { extract_ok = false; break; }
                    QFile out_f(QString::fromStdString(Common::FS::PathToUTF8String(dst)));
                    if (!out_f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                        zf.close();
                        extract_ok = false;
                        break;
                    }
                    qint64 n = 0;
                    while ((n = zf.read(buf.data(), static_cast<qint64>(buf.size()))) > 0) {
                        if (out_f.write(buf.data(), n) != n) { extract_ok = false; break; }
                    }
                    zf.close();
                    out_f.close();
                    if (!extract_ok) break;
                    if (base == QStringLiteral("prod.keys")) prod_found = true;
                }
                ++idx;
                report_progress((idx * 100) / total_entries, tr("Установка ключей дешифрования..."));
            }
            zip.close();
            cleanup_archive();

            if (extract_ok && prod_found) {
                finish_on_ui(true, tr("Ключи дешифрования успешно установлены!"), true, true);
            } else {
                finish_on_ui(false, is_canceled() ? tr("Установка отменена.")
                                                  : tr("Не удалось обнаружить или скопировать ключи prod.keys."),
                             false, false);
            }
        }
    });
}

void OnlineToolsDialog::HandleInstallationCompleted(bool success, const QString& message) {
    m_is_installing = false;
    m_list_widget->setEnabled(true);
    m_btn_refresh->setEnabled(true);
    m_btn_install->setEnabled(true);

    if (success) {
        m_status_label->setText(message);
        QtCommon::Frontend::Information(this, tr("Установка завершена"), message);
        accept();
    } else {
        m_status_label->setText(message);
        QtCommon::Frontend::Critical(this, tr("Ошибка установки"), message);
    }
}

void OnlineToolsDialog::CancelOperation() {
    if (m_is_downloading) {
        if (m_current_reply) {
            m_current_reply->abort();
            m_current_reply->deleteLater();
            m_current_reply = nullptr;
        }
        if (m_file && m_file->isOpen()) {
            m_file->close();
        }
        m_is_downloading = false;
        m_btn_install->setEnabled(true);
        m_btn_refresh->setEnabled(true);
        m_list_widget->setEnabled(true);
        m_status_label->setText(tr("Загрузка отменена."));
        return;
    }
    if (m_is_installing) {
        m_cancel_install.store(true);
        if (m_install_thread.joinable()) {
            m_install_thread.request_stop();
        }
        m_status_label->setText(tr("Отмена установки..."));
        return;
    }
    reject();
}

QString OnlineToolsDialog::FormatBytes(qint64 bytes) {
    if (bytes < 1024) {
        return tr("%1 Б").arg(bytes);
    } else if (bytes < 1024 * 1024) {
        return tr("%1 КБ").arg(QString::number(bytes / 1024.0, 'f', 1));
    } else if (bytes < 1024LL * 1024 * 1024) {
        return tr("%1 МБ").arg(QString::number(bytes / (1024.0 * 1024.0), 'f', 1));
    } else {
        return tr("%1 ГБ").arg(QString::number(bytes / (1024.0 * 1024.0 * 1024.0), 'f', 2));
    }
}

int OnlineToolsDialog::CompareVersions(const QString& va, const QString& vb) {
    auto parse_ver = [](QString str) -> std::tuple<int, int, int, int, int> {
        if (str.endsWith(QStringLiteral(".zip"), Qt::CaseInsensitive)) {
            str.chop(4);
        }
        const bool is_rebootless = str.contains(QStringLiteral("Rebootless"), Qt::CaseInsensitive);

        QString clean;
        for (const QChar c : str) {
            if (c.isDigit() || c == QLatin1Char('.')) {
                clean.append(c);
            } else {
                clean.append(QLatin1Char('.'));
            }
        }
        const auto parts = clean.split(QLatin1Char('.'), Qt::SkipEmptyParts);
        const int p0 = parts.size() > 0 ? parts[0].toInt() : 0;
        const int p1 = parts.size() > 1 ? parts[1].toInt() : 0;
        const int p2 = parts.size() > 2 ? parts[2].toInt() : 0;
        const int p3 = parts.size() > 3 ? parts[3].toInt() : 0;
        const int p4 = is_rebootless ? 1 : 0;
        return {p0, p1, p2, p3, p4};
    };

    const auto ta = parse_ver(va);
    const auto tb = parse_ver(vb);
    if (ta > tb) {
        return 1;
    }
    if (ta < tb) {
        return -1;
    }
    return 0;
}
