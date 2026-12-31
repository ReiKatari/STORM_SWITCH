// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "storm_save_sync_dialog.h"
#include "storm_switch/sync_v2_helper.h"

#include <chrono>
#include <fstream>
#include <QApplication>
#include <QClipboard>
#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QUrl>
#include <QDirIterator>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QHostAddress>
#include <QHostInfo>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QNetworkInterface>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPainter>
#include <QPainterPath>
#include <QProgressBar>
#include <QPushButton>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QTableWidget>
#include <QSettings>
#include <QTableWidgetItem>
#include <QTimer>
#include <QUrlQuery>
#include <QVBoxLayout>

#include "common/fs/fs.h"
#include "common/fs/path_util.h"
#include "common/scm_rev.h"
#include "core/core.h"
#include "core/hle/service/game_fix_database.h"
#include "storm_switch/main_window.h"
#include "qt_common/titledb.h"
#include "qt_common/util/compress.h"
#include <QMenu>
#include <QUuid>
#include <quazipfile.h>
#include <quazipfileinfo.h>
#include "storm_switch/configuration/storm_ui_structure_helper.h"
#include "storm_switch/common/storm_theme.h"
#include "storm_switch/common/storm_design_engine.h"
#include "storm_switch/common/storm_network_manager.h"


namespace {

enum class DialogIcon {
    Refresh,
    Search,
    Folder,
    FolderOpen,
    Download,
    Upload,
    Pause,
    Play,
    Cancel,
    Check,
    Copy,
    Network,
    Link,
    Cloud,
    TimeMachine,
    Plus,
    Restore,
    Sync,
    Warning,
};

static QIcon MakeDialogVectorIcon(DialogIcon kind, const QColor& color, int size = 16) {
    const int px_size = size * 2;
    QPixmap pix(px_size, px_size);
    pix.fill(Qt::transparent);

    QPainter p(&pix);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);

    QPen pen(color);
    pen.setWidthF(qMax(1.6, 1.8 * (px_size / 16.0)));
    pen.setCapStyle(Qt::RoundCap);
    pen.setJoinStyle(Qt::RoundJoin);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);

    const qreal s = px_size;

    switch (kind) {
    case DialogIcon::Refresh:
    case DialogIcon::Sync: {
        QRectF arc_rect(s * 0.16, s * 0.16, s * 0.68, s * 0.68);
        p.drawArc(arc_rect, 40 * 16, 270 * 16);
        QPointF head_pt(s * 0.76, s * 0.32);
        p.drawLine(head_pt, QPointF(s * 0.88, s * 0.18));
        p.drawLine(head_pt, QPointF(s * 0.62, s * 0.18));
        break;
    }
    case DialogIcon::Search: {
        p.drawEllipse(QRectF(s * 0.16, s * 0.16, s * 0.44, s * 0.44));
        p.drawLine(QPointF(s * 0.50, s * 0.50), QPointF(s * 0.84, s * 0.84));
        break;
    }
    case DialogIcon::Folder:
    case DialogIcon::FolderOpen: {
        QPainterPath path;
        path.moveTo(s * 0.14, s * 0.28);
        path.lineTo(s * 0.40, s * 0.28);
        path.lineTo(s * 0.48, s * 0.38);
        path.lineTo(s * 0.86, s * 0.38);
        path.lineTo(s * 0.86, s * 0.76);
        path.lineTo(s * 0.14, s * 0.76);
        path.closeSubpath();
        p.drawPath(path);
        break;
    }
    case DialogIcon::Download: {
        p.drawLine(QPointF(s * 0.50, s * 0.16), QPointF(s * 0.50, s * 0.62));
        p.drawLine(QPointF(s * 0.30, s * 0.44), QPointF(s * 0.50, s * 0.62));
        p.drawLine(QPointF(s * 0.70, s * 0.44), QPointF(s * 0.50, s * 0.62));
        p.drawLine(QPointF(s * 0.20, s * 0.68), QPointF(s * 0.20, s * 0.82));
        p.drawLine(QPointF(s * 0.20, s * 0.82), QPointF(s * 0.80, s * 0.82));
        p.drawLine(QPointF(s * 0.80, s * 0.82), QPointF(s * 0.80, s * 0.68));
        break;
    }
    case DialogIcon::Upload: {
        p.drawLine(QPointF(s * 0.50, s * 0.62), QPointF(s * 0.50, s * 0.18));
        p.drawLine(QPointF(s * 0.30, s * 0.36), QPointF(s * 0.50, s * 0.18));
        p.drawLine(QPointF(s * 0.70, s * 0.36), QPointF(s * 0.50, s * 0.18));
        p.drawLine(QPointF(s * 0.20, s * 0.68), QPointF(s * 0.20, s * 0.82));
        p.drawLine(QPointF(s * 0.20, s * 0.82), QPointF(s * 0.80, s * 0.82));
        p.drawLine(QPointF(s * 0.80, s * 0.82), QPointF(s * 0.80, s * 0.68));
        break;
    }
    case DialogIcon::Pause: {
        p.drawLine(QPointF(s * 0.34, s * 0.20), QPointF(s * 0.34, s * 0.80));
        p.drawLine(QPointF(s * 0.66, s * 0.20), QPointF(s * 0.66, s * 0.80));
        break;
    }
    case DialogIcon::Play: {
        QPainterPath path;
        path.moveTo(s * 0.28, s * 0.20);
        path.lineTo(s * 0.80, s * 0.50);
        path.lineTo(s * 0.28, s * 0.80);
        path.closeSubpath();
        p.fillPath(path, color);
        break;
    }
    case DialogIcon::Cancel: {
        p.drawLine(QPointF(s * 0.24, s * 0.24), QPointF(s * 0.76, s * 0.76));
        p.drawLine(QPointF(s * 0.76, s * 0.24), QPointF(s * 0.24, s * 0.76));
        break;
    }
    case DialogIcon::Check: {
        p.drawLine(QPointF(s * 0.18, s * 0.50), QPointF(s * 0.40, s * 0.76));
        p.drawLine(QPointF(s * 0.40, s * 0.76), QPointF(s * 0.82, s * 0.24));
        break;
    }
    case DialogIcon::Copy: {
        p.drawRoundedRect(QRectF(s * 0.32, s * 0.16, s * 0.52, s * 0.52), s * 0.08, s * 0.08);
        p.drawRoundedRect(QRectF(s * 0.16, s * 0.32, s * 0.52, s * 0.52), s * 0.08, s * 0.08);
        break;
    }
    case DialogIcon::Network: {
        p.drawEllipse(QRectF(s * 0.16, s * 0.16, s * 0.68, s * 0.68));
        p.drawLine(QPointF(s * 0.16, s * 0.50), QPointF(s * 0.84, s * 0.50));
        p.drawEllipse(QRectF(s * 0.32, s * 0.16, s * 0.36, s * 0.68));
        break;
    }
    case DialogIcon::Link: {
        p.drawRoundedRect(QRectF(s * 0.16, s * 0.30, s * 0.38, s * 0.40), s * 0.14, s * 0.14);
        p.drawRoundedRect(QRectF(s * 0.46, s * 0.30, s * 0.38, s * 0.40), s * 0.14, s * 0.14);
        break;
    }
    case DialogIcon::Cloud: {
        QPainterPath path;
        path.moveTo(s * 0.24, s * 0.68);
        path.lineTo(s * 0.76, s * 0.68);
        path.arcTo(QRectF(s * 0.62, s * 0.42, s * 0.26, s * 0.26), -90, 180);
        path.arcTo(QRectF(s * 0.36, s * 0.24, s * 0.36, s * 0.36), 0, 180);
        path.arcTo(QRectF(s * 0.14, s * 0.44, s * 0.24, s * 0.24), 90, 180);
        path.closeSubpath();
        p.drawPath(path);
        break;
    }
    case DialogIcon::TimeMachine: {
        p.drawEllipse(QRectF(s * 0.16, s * 0.16, s * 0.68, s * 0.68));
        p.drawLine(QPointF(s * 0.50, s * 0.30), QPointF(s * 0.50, s * 0.50));
        p.drawLine(QPointF(s * 0.50, s * 0.50), QPointF(s * 0.68, s * 0.50));
        break;
    }
    case DialogIcon::Plus: {
        p.drawLine(QPointF(s * 0.20, s * 0.50), QPointF(s * 0.80, s * 0.50));
        p.drawLine(QPointF(s * 0.50, s * 0.20), QPointF(s * 0.50, s * 0.80));
        break;
    }
    case DialogIcon::Restore: {
        p.drawLine(QPointF(s * 0.50, s * 0.24), QPointF(s * 0.24, s * 0.50));
        p.drawLine(QPointF(s * 0.24, s * 0.50), QPointF(s * 0.50, s * 0.76));
        p.drawLine(QPointF(s * 0.76, s * 0.24), QPointF(s * 0.50, s * 0.50));
        p.drawLine(QPointF(s * 0.50, s * 0.50), QPointF(s * 0.76, s * 0.76));
        break;
    }
    case DialogIcon::Warning: {
        QPainterPath path;
        path.moveTo(s * 0.50, s * 0.16);
        path.lineTo(s * 0.86, s * 0.80);
        path.lineTo(s * 0.14, s * 0.80);
        path.closeSubpath();
        p.drawPath(path);
        p.drawLine(QPointF(s * 0.50, s * 0.38), QPointF(s * 0.50, s * 0.58));
        p.drawPoint(QPointF(s * 0.50, s * 0.70));
        break;
    }
    }

    p.end();
    return QIcon(pix);
}

bool IsValidTitleId(const QString& title_id) {
    static const QRegularExpression re(QStringLiteral("^[0-9A-Fa-f]{16}$"));
    return re.match(title_id).hasMatch();
}

bool ExtractZipSafely(const QString& zip_path, const std::filesystem::path& target_dir) {
    QuaZip zip(zip_path);
    if (!zip.open(QuaZip::mdUnzip)) return false;
    std::error_code ec;
    std::filesystem::create_directories(target_dir, ec);
    const auto canonical_root = std::filesystem::weakly_canonical(target_dir, ec);
    if (ec || !zip.goToFirstFile()) return false;
    bool any_ok = false;
    do {
        QString name = zip.getCurrentFileName().replace(QLatin1Char('\\'), QLatin1Char('/'));
        if (name.isEmpty() || name.startsWith(QLatin1Char('/')) || name.contains(QLatin1Char(':'))) continue;
        QuaZipFileInfo64 info;
        if (!zip.getCurrentFileInfo(&info) || info.isSymbolicLink()) continue;
        const auto dest = std::filesystem::weakly_canonical(
            canonical_root / Common::FS::ToU8String(name.toStdString()), ec);
        if (ec) continue;
        const auto rel = dest.lexically_relative(canonical_root);
        if (rel.empty() || *rel.begin() == ".." || (!name.endsWith(QLatin1Char('/')) && *rel.begin() == ".")) continue;
        if (name.endsWith(QLatin1Char('/'))) {
            std::filesystem::create_directories(dest, ec);
            any_ok = true;
            continue;
        }
        std::filesystem::create_directories(dest.parent_path(), ec);
        QuaZipFile in_file(&zip);
        QFile out_file(QString::fromStdString(Common::FS::PathToUTF8String(dest)));
        if (!in_file.open(QIODevice::ReadOnly) || !out_file.open(QIODevice::WriteOnly)) return false;
        char buf[65536];
        while (!in_file.atEnd()) {
            const qint64 n = in_file.read(buf, sizeof(buf));
            if (n <= 0 || out_file.write(buf, n) != n) return false;
        }
        any_ok = true;
    } while (zip.goToNextFile());
    zip.close();
    return any_ok && zip.getZipError() == 0;
}

QString MakeUniqueTempZipPath(const QString& prefix, const QString& title_id) {
    const QString uid = QUuid::createUuid().toString(QUuid::WithoutBraces).left(8);
    return QDir::tempPath() + QStringLiteral("/%1_%2_%3.zip").arg(prefix, title_id, uid);
}

} // namespace

// ---------------------------------------------------------------------------
// StormSaveConflictDialog implementation
// ---------------------------------------------------------------------------

StormSaveConflictDialog::StormSaveConflictDialog(QWidget* parent, const StormSaveItem& item,
                                                 const QString& local_device_name,
                                                 const QString& remote_device_name,
                                                 const QString& local_path,
                                                 const QString& remote_path)
    : QDialog(parent) {
    setWindowTitle(tr("STORM SAVE SYNC - Разрешение конфликта сохранений"));
    resize(960, 560);
    setMinimumSize(820, 480);

    const StormTheme::Palette pal = StormTheme::GetThemePalette();
    setProperty("_stormDialogThemed", true);
    setStyleSheet(StormDesign::BuildDialogStylesheet(pal) + QStringLiteral(
        "QFrame#CardLocal, QFrame#CardRemote { background: %1; border: 1px solid %2; border-radius: 8px; padding: 12px; }"
        "QLabel#CardTitle { color: %3; font-size: 13px; font-weight: bold; }"
        "QLabel#CardDetail { color: %4; font-size: 12px; }"
        "QPushButton#HeroBtn { background-color: %3; border: 1px solid %3; border-radius: 7px; padding: 6px 16px; color: %5; font-weight: 700; min-height: 24px; }"
        "QPushButton#HeroBtn:hover { background-color: %6; border: 1px solid %6; color: %7; }"
        "QPushButton#HeroBtn:pressed { background-color: %3; border: 1px solid %3; padding: 7px 16px 5px 16px; color: %5; }"
        "QPushButton#HeroBtn:focus { border: 1.5px solid %5; outline: none; }"
    ).arg(pal.card, pal.border, pal.accent, pal.textPrimary,
          StormTheme::ContrastTextForHex(pal.accent), pal.accentHover,
          StormTheme::ContrastTextForHex(pal.accentHover)));

    auto* main_layout = new QVBoxLayout(this);
    main_layout->setSpacing(14);
    main_layout->setContentsMargins(18, 18, 18, 18);

    auto* header_lbl = new QLabel(tr("Обнаружен конфликт версий сохранения"), this);
    header_lbl->setStyleSheet(QStringLiteral("font-size: 16px; font-weight: bold; color: %1;").arg(pal.accent));
    main_layout->addWidget(header_lbl);

    auto* desc_lbl = new QLabel(
        tr("Для игры %1 [%2] обнаружены разные версии сохранения на текущем и удалённом устройствах.\n"
           "Сравните данные создания и выберите действие.")
            .arg(item.title_name.isEmpty() ? item.title_id : item.title_name, item.title_id),
        this);
    desc_lbl->setStyleSheet(QStringLiteral("color: %1; font-size: 12px;").arg(pal.textSecondary));
    desc_lbl->setWordWrap(true);
    main_layout->addWidget(desc_lbl);

    auto* cards_layout = new QHBoxLayout();
    cards_layout->setSpacing(14);

    // Local Card
    auto* local_card = new QFrame(this);
    local_card->setObjectName(QStringLiteral("CardLocal"));
    auto* local_layout = new QVBoxLayout(local_card);
    local_layout->setSpacing(8);

    auto* local_title = new QLabel(
        tr("Текущее устройство (%1)").arg(local_device_name.isEmpty() ? tr("ПК") : local_device_name),
        local_card);
    local_title->setObjectName(QStringLiteral("CardTitle"));
    local_layout->addWidget(local_title);

    auto* local_date = new QLabel(
        tr("Дата и время: %1").arg(item.local_date_str.isEmpty() ? tr("Нет данных") : item.local_date_str),
        local_card);
    local_date->setObjectName(QStringLiteral("CardDetail"));
    local_layout->addWidget(local_date);

    auto* local_size = new QLabel(
        tr("Размер данных: %1").arg(StormSaveSyncDialog::FormatSize(item.local_size_bytes)),
        local_card);
    local_size->setObjectName(QStringLiteral("CardDetail"));
    local_layout->addWidget(local_size);

    auto* local_files = new QLabel(
        tr("Файлов: %1").arg(item.local_file_count),
        local_card);
    local_files->setObjectName(QStringLiteral("CardDetail"));
    local_layout->addWidget(local_files);

    if (!local_path.isEmpty()) {
        auto* local_path_lbl = new QLabel(local_card);
        local_path_lbl->setObjectName(QStringLiteral("CardDetail"));
        local_path_lbl->setText(tr("Путь: %1").arg(fontMetrics().elidedText(local_path, Qt::ElideMiddle, 560)));
        local_path_lbl->setToolTip(local_path);
        local_layout->addWidget(local_path_lbl);
    }
    local_layout->addStretch();
    cards_layout->addWidget(local_card);

    // Remote Card
    auto* remote_card = new QFrame(this);
    remote_card->setObjectName(QStringLiteral("CardRemote"));
    auto* remote_layout = new QVBoxLayout(remote_card);
    remote_layout->setSpacing(8);

    auto* remote_title = new QLabel(
        tr("Удалённое устройство (%1)").arg(remote_device_name.isEmpty() ? tr("Телефон / Узел") : remote_device_name),
        remote_card);
    remote_title->setObjectName(QStringLiteral("CardTitle"));
    remote_layout->addWidget(remote_title);

    auto* remote_date = new QLabel(
        tr("Дата и время: %1").arg(item.remote_date_str.isEmpty() ? tr("Нет данных") : item.remote_date_str),
        remote_card);
    remote_date->setObjectName(QStringLiteral("CardDetail"));
    remote_layout->addWidget(remote_date);

    auto* remote_size = new QLabel(
        tr("Размер данных: %1").arg(StormSaveSyncDialog::FormatSize(item.remote_size_bytes)),
        remote_card);
    remote_size->setObjectName(QStringLiteral("CardDetail"));
    remote_layout->addWidget(remote_size);

    auto* remote_files = new QLabel(
        tr("Файлов: %1").arg(item.remote_file_count),
        remote_card);
    remote_files->setObjectName(QStringLiteral("CardDetail"));
    remote_layout->addWidget(remote_files);

    if (!remote_path.isEmpty()) {
        auto* remote_path_lbl = new QLabel(remote_card);
        remote_path_lbl->setObjectName(QStringLiteral("CardDetail"));
        remote_path_lbl->setText(tr("Путь: %1").arg(fontMetrics().elidedText(remote_path, Qt::ElideMiddle, 560)));
        remote_path_lbl->setToolTip(remote_path);
        remote_layout->addWidget(remote_path_lbl);
    }
    remote_layout->addStretch();
    cards_layout->addWidget(remote_card);

    main_layout->addLayout(cards_layout);

    // Action buttons
    auto* btn_layout = new QHBoxLayout();
    btn_layout->setSpacing(10);

    auto* btn_replace_local = new QPushButton(tr("Заменить локальное"), this);
    btn_replace_local->setIcon(MakeDialogVectorIcon(DialogIcon::Download, QColor(pal.accent), 16));
    btn_replace_local->setMinimumWidth(150);
    btn_replace_local->setMinimumHeight(32);
    btn_replace_local->setToolTip(tr("Скачать сохранение с удалённого устройства и перезаписать локальное"));
    connect(btn_replace_local, &QPushButton::clicked, this, [this]() { m_action = StormConflictAction::ReplaceCurrent; accept(); });

    auto* btn_replace_remote = new QPushButton(tr("Заменить на удалённом"), this);
    btn_replace_remote->setIcon(MakeDialogVectorIcon(DialogIcon::Upload, QColor(pal.accent), 16));
    btn_replace_remote->setMinimumWidth(160);
    btn_replace_remote->setMinimumHeight(32);
    btn_replace_remote->setToolTip(tr("Отправить локальное сохранение на удалённое устройство"));
    connect(btn_replace_remote, &QPushButton::clicked, this, [this]() { m_action = StormConflictAction::ReplaceRemote; accept(); });

    auto* btn_keep_both = new QPushButton(tr("Сохранить оба варианта"), this);
    btn_keep_both->setObjectName(QStringLiteral("HeroBtn"));
    btn_keep_both->setIcon(MakeDialogVectorIcon(DialogIcon::Check, Qt::white, 16));
    btn_keep_both->setMinimumWidth(170);
    btn_keep_both->setMinimumHeight(32);
    btn_keep_both->setToolTip(tr("Создать резервную копию со штампом даты и времени на обоих устройствах"));
    connect(btn_keep_both, &QPushButton::clicked, this, [this]() { m_action = StormConflictAction::KeepBoth; accept(); });

    auto* btn_cancel = new QPushButton(tr("Отмена"), this);
    btn_cancel->setMinimumWidth(110);
    btn_cancel->setMinimumHeight(32);
    connect(btn_cancel, &QPushButton::clicked, this, [this]() { m_action = StormConflictAction::Cancel; reject(); });

    btn_layout->addWidget(btn_replace_local);
    btn_layout->addWidget(btn_replace_remote);
    btn_layout->addWidget(btn_keep_both);
    btn_layout->addStretch();
    btn_layout->addWidget(btn_cancel);

    main_layout->addLayout(btn_layout);
}

// ---------------------------------------------------------------------------
// StormSaveSyncDialog implementation
// ---------------------------------------------------------------------------

StormSaveSyncDialog::StormSaveSyncDialog(QWidget* parent, u64 target_program_id)
    : QDialog(parent), m_target_program_id(target_program_id) {
    setWindowTitle(tr("STORM SAVE SYNC - Кроссплатформенная синхронизация сохранений"));
    resize(1220, 740);
    setMinimumSize(880, 560);

    m_network_mgr = StormNetwork::SharedManager();

    SetupUI(); SyncV2Helper::AttachSyncV2Bar(this, layout());
    ApplyStormStyles();
    StartHostServer();
    ScanLocalSaves();
    PopulateTable();

    // Auto-discover on start
    QTimer::singleShot(250, this, &StormSaveSyncDialog::BroadcastDiscovery);
    StormUI::StructureEngine::ModernizeForm(this);
    StormUI::StructureEngine::InstallEscDismiss(this);
}

StormSaveSyncDialog::~StormSaveSyncDialog() {
    StopHostServer();
}

QString StormSaveSyncDialog::FormatDateTime(const QDateTime& dt) {
    if (!dt.isValid()) {
        return QStringLiteral("-");
    }
    return dt.toString(QStringLiteral("dd.MM.yyyy HH:mm"));
}

QString StormSaveSyncDialog::FormatSize(qint64 bytes) {
    if (bytes <= 0) return StormFormat::ReadableByteSize(0);
    return StormFormat::ReadableByteSize(static_cast<qulonglong>(bytes));
}

QString StormSaveSyncDialog::GenerateSessionToken() {
    const quint32 r1 = QRandomGenerator::system()->generate();
    const quint32 r2 = QRandomGenerator::system()->generate();
    return QString::asprintf("%08X%04X", r1, static_cast<unsigned>(r2 & 0xFFFFU));
}

bool StormSaveSyncDialog::IsPrivateLanIpv4(const QHostAddress& addr) {
    bool ok = false;
    const quint32 ip = addr.toIPv4Address(&ok);
    if (!ok) return false;
    const quint8 a = static_cast<quint8>((ip >> 24) & 0xFF);
    const quint8 b = static_cast<quint8>((ip >> 16) & 0xFF);
    if (a == 10 || a == 127) return true;
    if (a == 192 && b == 168) return true;
    if (a == 172 && b >= 16 && b <= 31) return true;
    if (a == 100 && b >= 64 && b <= 127) return true; // Tailscale / CGNAT VPN
    if (a == 169 && b == 254) return true;
    return false;
}

static bool ConstantTimeTokenEquals(const QString& a, const QString& b) {
    const QByteArray ba = a.trimmed().toUpper().toUtf8();
    const QByteArray bb = b.trimmed().toUpper().toUtf8();
    if (ba.isEmpty() || ba.size() != bb.size()) return false;
    unsigned char diff = 0;
    for (qsizetype i = 0; i < ba.size(); ++i) {
        diff |= static_cast<unsigned char>(ba[i] ^ bb[i]);
    }
    return diff == 0;
}

QString StormSaveSyncDialog::GenerateConnectionKey(const QHostAddress& ip, quint16 port,
                                                   const QString& session_token) {
    quint32 ipv4 = ip.toIPv4Address();
    const QString base = QString::asprintf("STORM-%08X-%04X", ipv4, port);
    if (!session_token.trimmed().isEmpty()) {
        return QStringLiteral("%1-%2").arg(base, session_token.trimmed().toUpper());
    }
    return base;
}

bool StormSaveSyncDialog::ParseConnectionKey(const QString& raw_key, QString& out_ip,
                                             quint16& out_port, QString* out_token) {
    if (out_token) out_token->clear();
    QString key = raw_key.trimmed();
    if (key.isEmpty()) return false;

    if (key.startsWith(QStringLiteral("http://"), Qt::CaseInsensitive)) {
        key = key.mid(7);
    } else if (key.startsWith(QStringLiteral("https://"), Qt::CaseInsensitive)) {
        key = key.mid(8);
    }
    while (key.endsWith(QLatin1Char('/'))) {
        key.chop(1);
    }
    key = key.trimmed();
    if (key.isEmpty()) return false;

    static const QRegularExpression storm_pattern(
        QStringLiteral(R"(^STORM-([0-9A-Fa-f]{8})-([0-9A-Fa-f]{4})(?:-([0-9A-Fa-f]{8,64}))?$)"),
        QRegularExpression::CaseInsensitiveOption);
    auto match = storm_pattern.match(key);
    if (match.hasMatch()) {
        bool ok_ip = false;
        bool ok_port = false;
        quint32 ipv4 = match.captured(1).toUInt(&ok_ip, 16);
        quint16 p = match.captured(2).toUShort(&ok_port, 16);
        if (ok_ip && ok_port && p > 0) {
            out_ip = QHostAddress(ipv4).toString();
            out_port = p;
            if (out_token) *out_token = match.captured(3).toUpper();
            return true;
        }
    }

    QString token_part;
    const int at_idx = key.indexOf(QLatin1Char('@'));
    if (at_idx != -1) {
        token_part = key.mid(at_idx + 1).trimmed().toUpper();
        key = key.left(at_idx).trimmed();
    }

    if (key.contains(QLatin1Char(':'))) {
        const QStringList parts = key.split(QLatin1Char(':'));
        if (parts.size() == 2) {
            out_ip = parts[0].trimmed();
            bool ok = false;
            quint16 p = parts[1].trimmed().toUShort(&ok);
            if (ok && p > 0) {
                out_port = p;
                if (out_token) *out_token = token_part;
                return true;
            }
        }
    }

    if (!key.isEmpty() && !key.contains(QLatin1Char(' '))) {
        out_ip = key;
        out_port = 28443;
        if (out_token) *out_token = token_part;
        return true;
    }

    return false;
}

static QString CleanGameTitle(QString title) {
    if (title.isEmpty()) return title;
    title.remove(QRegularExpression(QStringLiteral(R"(\.(nsp|xci|nsz|xcz)$)"), QRegularExpression::CaseInsensitiveOption));
    title.remove(QRegularExpression(QStringLiteral(R"(\[[^\]]*\])")));
    title.remove(QRegularExpression(QStringLiteral(R"(\([^\)]*\))")));
    title.remove(QRegularExpression(QStringLiteral(R"(\b(v\d+(\.\d+)*)\b)"), QRegularExpression::CaseInsensitiveOption));
    title.replace(QLatin1Char('_'), QLatin1Char(' '));
    title = title.simplified().trimmed();
    return title;
}

QString StormSaveSyncDialog::ResolveGameTitle(const QString& title_id) const {
    const QString clean_tid = title_id.trimmed().toUpper();
    bool ok_pid = false;
    const u64 pid = clean_tid.toULongLong(&ok_pid, 16);

    const u64 base_pid = ok_pid ? (pid & ~0x1FFFULL) : 0;

    // 1. Known Switch titles map (clean, verified canonical titles)
    if (ok_pid) {
        static const std::unordered_map<u64, const char*> s_known_titles = {
            {0x0100B11027658000ULL, "Defender of the Crown: The Legend Returns"},
            {0x010059D020C26000ULL, "Marvel Cosmic Invasion"},
            {0x010057901E9E6000ULL, "Underling Uprising"},
            {0x01002D001AD24000ULL, "Animal Well"},
            {0x010020D01AD24000ULL, "Animal Well"},
            {0x0100650017170000ULL, "Animal Well"},
            {0x0100C9E01B854000ULL, "Animal Well"},
            {0x010022201229A000ULL, "Super Robot Wars 30"},
            {0x0100B00B51230000ULL, "Grand Theft Auto V (GTA V Homebrew Port)"},
            {0x01000B900D8B0000ULL, "Cadence of Hyrule: Crypt of the NecroDancer"},
            {0x0100CEA007D08000ULL, "Crypt of the NecroDancer: Nintendo Switch Edition"},
            {0x0100BDA01AABC000ULL, "Rift of the NecroDancer"},
            {0x010015100B514000ULL, "Super Mario Bros. Wonder"},
            {0x01001B300B9BE000ULL, "Diablo III: Eternal Collection"},
            {0x010026800E304000ULL, "Super Robot Wars X"},
            {0x01002DA013484000ULL, "The Legend of Zelda: Skyward Sword HD"},
            {0x01002EF01A316000ULL, "Brotato"},
            {0x01002FC00412C000ULL, "Little Nightmares: Complete Edition"},
            {0x010097100EDD6000ULL, "Little Nightmares II"},
            {0x010066101A55A000ULL, "Little Nightmares III"},
            {0x0100307018934000ULL, "Signalis"},
            {0x010040502453E000ULL, "Vampire Crawlers"},
            {0x010042D00D900000ULL, "LEGO Star Wars: The Skywalker Saga"},
            {0x010044700DEB0000ULL, "Assassin's Creed: The Rebel Collection"},
            {0x01005CF01E784000ULL, "Teenage Mutant Ninja Turtles: Splintered Fate"},
            {0x01005EC01E6A4000ULL, "The Art of Dave the Diver"},
            {0x010063301BD50000ULL, "Super Robot Wars Y"},
            {0x01006560184E6000ULL, "Mortal Kombat 1"},
            {0x0100670014482000ULL, "Assassin's Creed: The Ezio Collection"},
            {0x01006BB00C6F0000ULL, "The Legend of Zelda: Link's Awakening"},
            {0x01006C900CC60000ULL, "Super Robot Wars T"},
            {0x0100726014352000ULL, "Diablo II: Resurrected"},
            {0x01007EF00011E000ULL, "The Legend of Zelda: Breath of the Wild"},
            {0x01007F600B134000ULL, "Assassin's Creed III: Remastered"},
            {0x010089A0197E4000ULL, "Vampire Survivors"},
            {0x01008BA02525A000ULL, "Dispatch"},
            {0x010094D023A28000ULL, "Drill Core"},
            {0x0100D59022590000ULL, "Scott Pilgrim vs. The World: The Game - Complete Edition"},
            {0x0100E65002BB8000ULL, "Stardew Valley"},
            {0x0100EC9010258000ULL, "Streets of Rage 4"},
            {0x0100F2200C984000ULL, "Mortal Kombat 11"},
            {0x0100F2C0115B6000ULL, "The Legend of Zelda: Tears of the Kingdom"},
            {0x0100BAC01E57E000ULL, "Ys X: Nordics"},
            {0x0100C6A0235D4000ULL, "Devil Jam"},
            {0x01008CF01BAAC000ULL, "The Legend of Zelda: Echoes of Wisdom"},
            {0x0100AC300919A000ULL, "Firewatch"},
            {0x010093801237C000ULL, "Metroid Dread"},
            {0x0100CA400E300000ULL, "Super Robot Wars V"},
            {0x010097F018538000ULL, "Dave the Diver"},
            {0x0100DDF01A03A000ULL, "Dave the Diver"},
            {0x010077001A8D4000ULL, "Brotato"},
            {0x0100BCB0176D0000ULL, "Hogwarts Legacy"},
            {0x0100B5B0112F8000ULL, "Hogwarts Legacy"},
            {0x0100D1801648E000ULL, "Hogwarts Legacy"},
            {0x010053201F9B4000ULL, "Persona 5 Royal"},
            {0x0100152000022000ULL, "Mario Kart 8 Deluxe"},
            {0x01001F5010DFA000ULL, "Pokémon Legends: Arceus"},
            {0x0100A3D008C5C000ULL, "Pokémon Scarlet"},
            {0x0100187003A36000ULL, "Pokémon Violet"},
            {0x010063B017DAE000ULL, "Batman: Arkham Knight"},
            {0x01007820195A6000ULL, "Batman: Arkham City"},
            {0x0100D6F015F70000ULL, "No Man's Sky"},
            {0x0100BB600DC30000ULL, "DOOM Eternal"},
            {0x010074F013262000ULL, "Xenoblade Chronicles 3"},
            {0x0100E95004038000ULL, "Xenoblade Chronicles 2"},
            {0x0100FF500E34A000ULL, "Xenoblade Chronicles: Definitive Edition"},
            {0x0100C88011246000ULL, "Disco Elysium: The Final Cut"},
            {0x01004D701742A000ULL, "Paper Mario: The Thousand-Year Door"},
            {0x0100D7C000B02000ULL, "Luigi's Mansion 3"},
            {0x01006F801BC4C000ULL, "Shin Megami Tensei V: Vengeance"},
            {0x01004A4010FEA000ULL, "Bayonetta 3"},
            {0x0100C6000EEA8000ULL, "Warhammer 40,000: Mechanicus"},
            {0x0100000000010000ULL, "Super Mario Odyssey"}
        };
        auto it = s_known_titles.find(pid);
        if (it != s_known_titles.end()) {
            return QString::fromUtf8(it->second);
        }
        if (base_pid != 0 && base_pid != pid) {
            it = s_known_titles.find(base_pid);
            if (it != s_known_titles.end()) {
                return QString::fromUtf8(it->second);
            }
        }
    }

    // 2. Check GameFixDatabase profile (ignoring synthetic universal profiles)
    if (ok_pid) {
        const auto* profile = Core::GameFixDatabase::GetProfile(pid);
        if (profile && !profile->game_name.empty()) {
            const auto& gn = profile->game_name;
            if (gn.rfind("Игра ", 0) != 0 && gn.rfind("Game ", 0) != 0 && gn != "Пользовательская игра") {
                return QString::fromStdString(gn);
            }
        }
        if (base_pid != 0 && base_pid != pid) {
            const auto* base_profile = Core::GameFixDatabase::GetProfile(base_pid);
            if (base_profile && !base_profile->game_name.empty()) {
                const auto& gn = base_profile->game_name;
                if (gn.rfind("Игра ", 0) != 0 && gn.rfind("Game ", 0) != 0 && gn != "Пользовательская игра") {
                    return QString::fromStdString(gn);
                }
            }
        }
    }

    // 3. Lookup from TitleDB
    TitleDB::TitleDatabase::Instance().WaitLoaded(std::chrono::milliseconds(1500));
    auto entry = TitleDB::TitleDatabase::Instance().Lookup(clean_tid.toStdString());
    if (entry && !entry->name.empty() && entry->name.rfind("Игра ", 0) != 0) {
        return CleanGameTitle(QString::fromStdString(entry->name));
    }
    if (ok_pid && base_pid != 0) {
        entry = TitleDB::TitleDatabase::Instance().Lookup(base_pid);
        if (entry && !entry->name.empty() && entry->name.rfind("Игра ", 0) != 0) {
            return CleanGameTitle(QString::fromStdString(entry->name));
        }
    }

    // 4. Check MainWindow game list and clean raw filename/brackets
    if (ok_pid) {
        if (auto* mw = MainWindow::GetInstance()) {
            QString lib_title = mw->GetGameTitleByProgramId(pid);
            if (lib_title.isEmpty() && base_pid != 0) {
                lib_title = mw->GetGameTitleByProgramId(base_pid);
            }
            if (!lib_title.isEmpty()) {
                const QString cleaned = CleanGameTitle(lib_title);
                if (!cleaned.isEmpty()) {
                    return cleaned;
                }
            }
        }
    }

    // 5. Check file_metadata_cache.json in cache directory
    const auto cache_file = Common::FS::GetEdenPath(Common::FS::EdenPath::CacheDir) / "game_list" / "file_metadata_cache.json";
    std::error_code ec;
    if (std::filesystem::exists(cache_file, ec)) {
        static std::unordered_map<QString, QString> s_cache_titles;
        static bool s_cache_loaded = false;
        if (!s_cache_loaded) {
            s_cache_loaded = true;
            QFile f(QString::fromStdString(cache_file.string()));
            if (f.open(QIODevice::ReadOnly)) {
                const auto doc = QJsonDocument::fromJson(f.readAll());
                if (doc.isObject()) {
                    const auto obj = doc.object();
                    for (auto it = obj.begin(); it != obj.end(); ++it) {
                        if (it.value().isObject()) {
                            const auto val_obj = it.value().toObject();
                            const QString tid = val_obj.value(QStringLiteral("id")).toString().trimmed().toUpper();
                            const QString name = val_obj.value(QStringLiteral("name")).toString().trimmed();
                            if (!tid.isEmpty() && !name.isEmpty()) {
                                s_cache_titles[tid] = name;
                            }
                        }
                    }
                }
            }
        }
        auto it = s_cache_titles.find(clean_tid);
        if (it != s_cache_titles.end()) {
            return CleanGameTitle(it->second);
        }
        if (ok_pid && base_pid != 0) {
            const QString base_hex = QString::asprintf("%016llX", static_cast<unsigned long long>(base_pid));
            it = s_cache_titles.find(base_hex);
            if (it != s_cache_titles.end()) {
                return CleanGameTitle(it->second);
            }
        }
    }

    return clean_tid;
}

void StormSaveSyncDialog::OnSwitchIpClicked() {
    if (m_available_ips.empty()) {
        QMessageBox::information(this, tr("Сетевые интерфейсы"), tr("Сетевые интерфейсы не найдены."));
        return;
    }

    const auto pal = StormTheme::GetThemePalette();
    QMenu menu(this);
    menu.setStyleSheet(QStringLiteral(
        "QMenu { background-color: %1; color: %2; border: 1px solid %3; padding: 4px; }"
        "QMenu::item { padding: 6px 14px; border-radius: 4px; font-weight: bold; }"
        "QMenu::item:selected { background-color: %4; color: %5; }"
    ).arg(pal.surface, pal.textPrimary, pal.border, pal.accent, StormTheme::ContrastTextForHex(pal.accent)));

    for (const auto& info : m_available_ips) {
        const QString text = (info.ip == m_local_ip)
            ? tr("%1 [Активен]").arg(info.name)
            : info.name;
        auto* action = menu.addAction(text);
        const QString chosen_ip = info.ip;
        connect(action, &QAction::triggered, this, [this, chosen_ip]() {
            m_local_ip = chosen_ip;
            m_local_public_key = GenerateConnectionKey(QHostAddress(m_local_ip), m_local_port);
            m_local_key = GenerateConnectionKey(QHostAddress(m_local_ip), m_local_port, m_local_session_token);
            m_local_key_label->setText(tr("Ключ: %1 (%2:%3)").arg(m_local_key, m_local_ip).arg(m_local_port));
            m_status_label->setText(tr("Выбран IP-адрес: %1").arg(m_local_ip));
        });
    }

    if (m_switch_ip_btn) {
        menu.exec(m_switch_ip_btn->mapToGlobal(QPoint(0, m_switch_ip_btn->height() + 2)));
    }
}

std::filesystem::path StormSaveSyncDialog::GetLocalSaveRootDir() const {
    const auto nand_dir = Common::FS::GetEdenPath(Common::FS::EdenPath::NANDDir);
    return nand_dir / "user" / "save" / "0000000000000000";
}

std::filesystem::path StormSaveSyncDialog::GetActiveUserSaveDir() const {
    const auto root = GetLocalSaveRootDir();
    std::error_code ec;
    if (std::filesystem::exists(root, ec)) {
        for (const auto& entry : std::filesystem::directory_iterator(root, ec)) {
            if (entry.is_directory()) {
                return entry.path();
            }
        }
    }
    const auto default_user_dir = root / "00000000000000010000000000000000";
    std::filesystem::create_directories(default_user_dir, ec);
    return default_user_dir;
}

std::filesystem::path StormSaveSyncDialog::GetLocalSaveDirForTitle(const QString& title_id) const {
    if (!IsValidTitleId(title_id)) return {};
    const auto root = GetLocalSaveRootDir();
    std::error_code ec;
    if (std::filesystem::exists(root, ec)) {
        for (const auto& user_entry : std::filesystem::directory_iterator(root, ec)) {
            if (user_entry.is_directory()) {
                const auto title_dir = user_entry.path() / title_id.toStdString();
                if (std::filesystem::exists(title_dir, ec)) {
                    return title_dir;
                }
            }
        }
    }
    return GetActiveUserSaveDir() / title_id.toStdString();
}

void StormSaveSyncDialog::SetupUI() {
    const auto pal = StormTheme::GetThemePalette();

    auto* main_layout = new QVBoxLayout(this);
    main_layout->setSpacing(12);
    main_layout->setContentsMargins(16, 16, 16, 16);

    // Header Card (Host Card)
    auto* header_card = new QFrame(this);
    header_card->setObjectName(QStringLiteral("HeaderCard"));
    auto* header_layout = new QHBoxLayout(header_card);
    header_layout->setContentsMargins(16, 12, 16, 12);

    auto* title_box = new QVBoxLayout();
    title_box->setSpacing(4);
    auto* title_lbl = new QLabel(tr("STORM SAVE SYNC"), header_card);
    title_lbl->setObjectName(QStringLiteral("AppTitle"));
    title_box->addWidget(title_lbl);

    const QString dev_name = QHostInfo::localHostName();
    auto* sub_lbl = new QLabel(
        tr("Кроссплатформенная синхронизация сохранений Switch • Устройство: %1").arg(dev_name.isEmpty() ? tr("ПК") : dev_name),
        header_card);
    sub_lbl->setObjectName(QStringLiteral("AppSubtitle"));
    title_box->addWidget(sub_lbl);
    header_layout->addLayout(title_box);
    header_layout->addStretch();

    // Local Key & Host Status box
    auto* key_box = new QVBoxLayout();
    key_box->setAlignment(Qt::AlignRight);
    key_box->setSpacing(5);

    auto* key_row = new QHBoxLayout();
    key_row->setSpacing(8);
    m_local_key_label = new QLabel(tr("Ключ: инициализация..."), header_card);
    m_local_key_label->setStyleSheet(QStringLiteral("font-family: monospace; font-size: 13px; font-weight: bold; color: %1; background: %2; border: 1px solid %3; border-radius: 6px; padding: 4px 10px;").arg(pal.accent, pal.inputBg, pal.border));
    key_row->addWidget(m_local_key_label);

    auto* copy_key_btn = new QPushButton(tr("Скопировать"), header_card);
    copy_key_btn->setIcon(MakeDialogVectorIcon(DialogIcon::Copy, QColor(pal.accent), 16));
    copy_key_btn->setMinimumWidth(128);
    copy_key_btn->setMinimumHeight(28);
    copy_key_btn->setToolTip(tr("Скопировать ключ этого устройства в буфер обмена"));
    connect(copy_key_btn, &QPushButton::clicked, this, &StormSaveSyncDialog::OnCopyKeyClicked);
    key_row->addWidget(copy_key_btn);

    m_switch_ip_btn = new QPushButton(tr("Сменить IP"), header_card);
    m_switch_ip_btn->setIcon(MakeDialogVectorIcon(DialogIcon::Network, QColor(pal.textPrimary), 16));
    m_switch_ip_btn->setMinimumHeight(28);
    m_switch_ip_btn->setToolTip(tr("Выбрать сетевой интерфейс и IP-адрес для подключения"));
    connect(m_switch_ip_btn, &QPushButton::clicked, this, &StormSaveSyncDialog::OnSwitchIpClicked);
    key_row->addWidget(m_switch_ip_btn);

    key_box->addLayout(key_row);

    m_host_status_label = new QLabel(tr("Сервер синхронизации активен"), header_card);
    m_host_status_label->setStyleSheet(QStringLiteral("font-size: 11px; color: %1; font-weight: bold;").arg(pal.is_light ? QStringLiteral("#047857") : QStringLiteral("#10B981")));
    key_box->addWidget(m_host_status_label);

    header_layout->addLayout(key_box);
    main_layout->addWidget(header_card);

    // Peer Connection Card
    auto* conn_frame = new QFrame(this);
    conn_frame->setObjectName(QStringLiteral("ConnFrame"));
    auto* conn_layout = new QHBoxLayout(conn_frame);
    conn_layout->setContentsMargins(14, 10, 14, 10);
    conn_layout->setSpacing(10);

    auto* enter_lbl = new QLabel(tr("Подключение к удалённому устройству:"), conn_frame);
    enter_lbl->setStyleSheet(QStringLiteral("font-weight: bold; color: %1;").arg(pal.textPrimary));
    conn_layout->addWidget(enter_lbl);

    m_remote_key_edit = new QLineEdit(conn_frame);
    m_remote_key_edit->setPlaceholderText(tr("Введите ключ (STORM-XXXXXXXX-YYYY) или IP:порт..."));
    m_remote_key_edit->setMinimumWidth(260);
    m_remote_key_edit->setClearButtonEnabled(true);
    conn_layout->addWidget(m_remote_key_edit);

    m_connect_btn = new QPushButton(tr("Подключить"), conn_frame);
    m_connect_btn->setIcon(MakeDialogVectorIcon(DialogIcon::Link, QColor(pal.accent), 16));
    m_connect_btn->setMinimumHeight(28);
    connect(m_connect_btn, &QPushButton::clicked, this, &StormSaveSyncDialog::OnConnectClicked);
    conn_layout->addWidget(m_connect_btn);

    m_search_btn = new QPushButton(tr("Поиск в сети"), conn_frame);
    m_search_btn->setIcon(MakeDialogVectorIcon(DialogIcon::Search, QColor(pal.textPrimary), 16));
    m_search_btn->setMinimumHeight(28);
    m_search_btn->setToolTip(tr("Поиск устройств STORM SWITCH в локальной сети Wi-Fi"));
    connect(m_search_btn, &QPushButton::clicked, this, &StormSaveSyncDialog::OnSearchDevicesClicked);
    conn_layout->addWidget(m_search_btn);

    m_discovered_combo = new QComboBox(conn_frame);
    m_discovered_combo->addItem(tr("Обнаруженные устройства в сети (0)"));
    m_discovered_combo->setMinimumWidth(270);
    m_discovered_combo->setMinimumHeight(28);
    connect(m_discovered_combo, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &StormSaveSyncDialog::OnDiscoveredDeviceSelected);
    conn_layout->addWidget(m_discovered_combo);

    QSettings settings;
    const bool saved_auto_sync = settings.value(QStringLiteral("StormSaveSync/auto_sync"), false).toBool();
    m_auto_sync_check = new QCheckBox(tr("Авто-синхронизация"), conn_frame);
    m_auto_sync_check->setChecked(saved_auto_sync);
    m_auto_sync_check->setToolTip(tr("Автоматически синхронизировать неконфликтующие сохранения при подключении"));
    connect(m_auto_sync_check, &QCheckBox::toggled, this, [](bool checked) {
        QSettings s;
        s.setValue(QStringLiteral("StormSaveSync/auto_sync"), checked);
    });
    conn_layout->addWidget(m_auto_sync_check);

    main_layout->addWidget(conn_frame);

    // Connection Status Strip
    m_connection_status_label = new QLabel(
        tr("Статус: не подключено к удалённому устройству. Введите ключ или выберите устройство из списка."),
        this);
    m_connection_status_label->setStyleSheet(QStringLiteral("font-size: 11px; color: %1; padding-left: 4px;").arg(pal.textSecondary));
    main_layout->addWidget(m_connection_status_label);

    // Search Bar
    auto* search_layout = new QHBoxLayout();
    search_layout->setSpacing(8);
    auto* search_icon_lbl = new QLabel(tr("Поиск:"), this);
    search_icon_lbl->setStyleSheet(QStringLiteral("font-weight: bold; color: %1; font-size: 12px;").arg(pal.accent));
    search_layout->addWidget(search_icon_lbl);

    m_search_edit = new QLineEdit(this);
    m_search_edit->setPlaceholderText(tr("Поиск сохранений по названию игры, Title ID или статусу..."));
    m_search_edit->setClearButtonEnabled(true);
    connect(m_search_edit, &QLineEdit::textChanged, this, &StormSaveSyncDialog::OnSearchFilterChanged);
    search_layout->addWidget(m_search_edit, 1);

    auto* portal_cloud_btn = new QPushButton(tr("Облачный слот портала"), this);
    portal_cloud_btn->setToolTip(tr("Двусторонняя синхронизация в 1 клик с облачным слотом портала STORM GAMES WORLD (/api/emulator/save-sync)"));
    portal_cloud_btn->setIcon(MakeDialogVectorIcon(DialogIcon::Cloud, Qt::white, 16));
    portal_cloud_btn->setMinimumHeight(28);
    connect(portal_cloud_btn, &QPushButton::clicked, this, [this]() {
        QString tid = m_target_program_id != 0 ? QStringLiteral("%1").arg(m_target_program_id, 16, 16, QLatin1Char('0')).toUpper() : QString{};
        if (m_saves_table && m_saves_table->currentRow() >= 0) {
            if (auto* cell = m_saves_table->item(m_saves_table->currentRow(), 1)) {
                tid = cell->text().trimmed();
            }
        }
        if (tid.isEmpty() && !m_items.isEmpty()) {
            tid = m_items.first().title_id;
        }
        QString portal_host = m_remote_key_edit && m_remote_key_edit->text().startsWith(QStringLiteral("https://"), Qt::CaseInsensitive)
            ? m_remote_key_edit->text().trimmed()
            : (qEnvironmentVariableIsSet("STORM_PORTAL_URL") ? qEnvironmentVariable("STORM_PORTAL_URL").trimmed() : QStringLiteral("https://stormgamesworld.ru"));
        while (portal_host.endsWith(QLatin1Char('/'))) {
            portal_host.chop(1);
        }
        if (!portal_host.startsWith(QStringLiteral("https://"), Qt::CaseInsensitive)) {
            m_status_label->setText(tr("Облачная синхронизация разрешена только по HTTPS."));
            return;
        }
        const QUrl sync_url(QStringLiteral("%1/api/emulator/save-sync").arg(portal_host));

        if (!IsValidTitleId(tid)) return;
        const auto save_dir = GetLocalSaveDirForTitle(tid);
        std::error_code ec;
        if (std::filesystem::exists(save_dir, ec)) {
            const QString temp_zip = QDir::tempPath() + QStringLiteral("/storm_portal_sync_%1.zip").arg(tid);
            QFile::remove(temp_zip);
            if (QtCommon::Compress::compressDir(temp_zip, QString::fromStdString(save_dir.string()))) {
                QFile f(temp_zip);
                if (f.open(QIODevice::ReadOnly)) {
                    const QByteArray b64 = f.readAll().toBase64();
                    f.close();
                    QFile::remove(temp_zip);

                    QJsonObject payload;
                    payload[QStringLiteral("gameId")] = tid;
                    payload[QStringLiteral("gameTitle")] = ResolveGameTitle(tid);
                    payload[QStringLiteral("platform")] = QStringLiteral("Nintendo Switch");
                    payload[QStringLiteral("versionTag")] = QStringLiteral("[STORM SWITCH]");
                    payload[QStringLiteral("slot")] = 1;
                    payload[QStringLiteral("kind")] = QStringLiteral("srm");
                    payload[QStringLiteral("dataBase64")] = QString::fromLatin1(b64);
                    payload[QStringLiteral("deviceLabel")] = QStringLiteral("STORM SWITCH Desktop");
                    payload[QStringLiteral("clientApp")] = QStringLiteral("STORM SWITCH");

                    QNetworkRequest req(sync_url);
                    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
                    auto* reply = m_network_mgr->post(req, QJsonDocument(payload).toJson(QJsonDocument::Compact));
                    connect(reply, &QNetworkReply::finished, this, [this, reply, tid]() {
                        reply->deleteLater();
                        if (reply->error() == QNetworkReply::NoError) {
                            const auto doc = QJsonDocument::fromJson(reply->readAll());
                            const QString token = doc.object().value(QStringLiteral("syncToken")).toString();
                            m_status_label->setText(tr("Облачный слот портала синхронизирован! Код: %1").arg(token));
                        } else {
                            m_status_label->setText(tr("Ошибка связи со шлюзом /api/emulator/save-sync"));
                        }
                    });
                    return;
                }
            }
        }
        // Pull from portal if no local save is selected
        const QUrl pull_url(QStringLiteral("%1/api/emulator/save-sync?gameId=%2&format=raw").arg(portal_host, tid));
        QNetworkRequest pull_req(pull_url);
        auto* pull_reply = m_network_mgr->get(pull_req);
        connect(pull_reply, &QNetworkReply::finished, this, [this, pull_reply, tid]() {
            pull_reply->deleteLater();
            if (pull_reply->error() != QNetworkReply::NoError) {
                m_status_label->setText(tr("Ошибка загрузки сохранения из облачного слота портала."));
                return;
            }
            const QByteArray raw = pull_reply->readAll();
            QByteArray zip_bytes;
            if (raw.size() >= 4 && raw[0] == 'P' && raw[1] == 'K' && raw[2] == 0x03 && raw[3] == 0x04) {
                zip_bytes = raw;
            } else {
                const auto doc = QJsonDocument::fromJson(raw);
                if (doc.isObject()) {
                    const QString b64 = doc.object().value(QStringLiteral("dataBase64")).toString();
                    if (!b64.isEmpty()) {
                        zip_bytes = QByteArray::fromBase64(b64.toLatin1());
                    }
                }
            }
            if (zip_bytes.size() < 4 || zip_bytes[0] != 'P' || zip_bytes[1] != 'K') {
                m_status_label->setText(tr("В облачном слоте портала нет валидного архива сохранения для %1.").arg(tid));
                return;
            }
            const auto target_dir = GetLocalSaveDirForTitle(tid);
            std::error_code backup_ec;
            if (std::filesystem::exists(target_dir, backup_ec)) {
                BackupLocalSave(tid);
            }
            const QString temp_zip = MakeUniqueTempZipPath(QStringLiteral("storm_portal_pull"), tid);
            QFile out_file(temp_zip);
            bool extracted = false;
            if (out_file.open(QIODevice::WriteOnly)) {
                out_file.write(zip_bytes);
                out_file.close();
                extracted = ExtractZipSafely(temp_zip, target_dir);
            }
            QFile::remove(temp_zip);
            if (extracted) {
                m_status_label->setText(tr("Сохранение %1 успешно загружено и распаковано из облачного слота!").arg(tid));
                ScanLocalSaves();
                PopulateTable();
            } else {
                m_status_label->setText(tr("Ошибка распаковки сохранения из облачного слота портала."));
            }
        });
    });
    search_layout->addWidget(portal_cloud_btn);

    auto* open_saves_btn = new QPushButton(tr("Папка сохранений"), this);
    open_saves_btn->setIcon(MakeDialogVectorIcon(DialogIcon::Folder, QColor(pal.textPrimary), 16));
    open_saves_btn->setMinimumHeight(28);
    open_saves_btn->setToolTip(tr("Открыть локальную папку сохранений NAND в Проводнике"));
    connect(open_saves_btn, &QPushButton::clicked, this, [this]() {
        const auto save_dir = GetActiveUserSaveDir();
        std::error_code ec;
        std::filesystem::create_directories(save_dir, ec);
        QDesktopServices::openUrl(QUrl::fromLocalFile(QString::fromStdString(Common::FS::PathToUTF8String(save_dir))));
    });
    search_layout->addWidget(open_saves_btn);
    main_layout->addLayout(search_layout);

    // Saves Table
    m_saves_table = new QTableWidget(this);
    m_saves_table->setColumnCount(6);
    m_saves_table->setHorizontalHeaderLabels({
        tr("Игра"),
        tr("Title ID"),
        tr("Локальное сохранение"),
        tr("Удалённое сохранение"),
        tr("Статус"),
        tr("Действие")
    });
    m_saves_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_saves_table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_saves_table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    m_saves_table->horizontalHeader()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    m_saves_table->horizontalHeader()->setSectionResizeMode(4, QHeaderView::ResizeToContents);
    m_saves_table->horizontalHeader()->setSectionResizeMode(5, QHeaderView::ResizeToContents);
    m_saves_table->verticalHeader()->setDefaultSectionSize(44);
    m_saves_table->verticalHeader()->setVisible(false);
    m_saves_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_saves_table->setAlternatingRowColors(true);
    connect(m_saves_table, &QTableWidget::cellDoubleClicked, this, &StormSaveSyncDialog::OnTableItemDoubleClicked);
    main_layout->addWidget(m_saves_table);

    // Progress Bar
    m_progress_bar = new QProgressBar(this);
    m_progress_bar->setRange(0, 100);
    m_progress_bar->setValue(0);
    m_progress_bar->setTextVisible(true);
    m_progress_bar->setVisible(false);
    main_layout->addWidget(m_progress_bar);

    // Bottom Bar
    auto* bottom_layout = new QHBoxLayout();
    bottom_layout->setSpacing(10);

    m_status_label = new QLabel(tr("Готово"), this);
    m_status_label->setStyleSheet(QStringLiteral("color: %1; font-size: 11px;").arg(pal.textSecondary));
    bottom_layout->addWidget(m_status_label);
    bottom_layout->addStretch();

    m_refresh_btn = new QPushButton(tr("Обновить"), this);
    m_refresh_btn->setIcon(MakeDialogVectorIcon(DialogIcon::Refresh, QColor(pal.textPrimary), 16));
    m_refresh_btn->setMinimumHeight(28);
    connect(m_refresh_btn, &QPushButton::clicked, this, &StormSaveSyncDialog::OnRefreshClicked);
    bottom_layout->addWidget(m_refresh_btn);

    auto* time_machine_btn = new QPushButton(tr("Тайм-машина (Бэкапы)"), this);
    time_machine_btn->setIcon(MakeDialogVectorIcon(DialogIcon::TimeMachine, QColor(168, 85, 247), 16));
    time_machine_btn->setMinimumHeight(28);
    StormDesign::ApplyDynamicProperty(time_machine_btn, "stormVariant", QStringLiteral("secondary"));
    time_machine_btn->setToolTip(tr("Просмотр и восстановление автоматических и ручных резервных копий сохранений"));
    connect(time_machine_btn, &QPushButton::clicked, this, &StormSaveSyncDialog::OnTimeMachineClicked);
    bottom_layout->addWidget(time_machine_btn);

    m_sync_all_btn = new QPushButton(tr("Синхронизировать всё"), this);
    const QString sync_fg = StormTheme::ContrastTextForHex(pal.accent);
    m_sync_all_btn->setIcon(MakeDialogVectorIcon(DialogIcon::Sync, QColor(sync_fg), 16));
    m_sync_all_btn->setMinimumHeight(28);
    StormDesign::ApplyDynamicProperty(m_sync_all_btn, "stormVariant", QStringLiteral("primary"));
    connect(m_sync_all_btn, &QPushButton::clicked, this, &StormSaveSyncDialog::OnSyncAllClicked);
    bottom_layout->addWidget(m_sync_all_btn);

    m_close_btn = new QPushButton(tr("Закрыть"), this);
    connect(m_close_btn, &QPushButton::clicked, this, &QDialog::accept);
    bottom_layout->addWidget(m_close_btn);

    main_layout->addLayout(bottom_layout);
}

void StormSaveSyncDialog::ApplyStormStyles() {
    const auto pal = StormTheme::GetThemePalette();
    const QString base_style = StormDesign::BuildDialogStylesheet(pal);

    const QString custom_style = QStringLiteral(
        "QFrame#HeaderCard, QFrame#ConnFrame {"
        "    background: %1;"
        "    border: 1px solid %2;"
        "    border-radius: 8px;"
        "}"
        "QLabel#AppTitle {"
        "    color: %3;"
        "    font-size: 18px;"
        "    font-weight: bold;"
        "    letter-spacing: 1px;"
        "}"
        "QLabel#AppSubtitle {"
        "    color: %4;"
        "    font-size: 12px;"
        "}"
        "QPushButton[syncActionState=\"synced\"] {"
        "    background: rgba(16, 185, 129, 0.16); border: 1px solid %8; color: %8;"
        "    border-radius: 6px; font-weight: bold; font-size: 11px; padding: 2px 8px;"
        "}"
        "QPushButton[syncActionState=\"synced\"]:disabled {"
        "    background: rgba(16, 185, 129, 0.10); border: 1px solid %8; color: %8;"
        "}"
        "QPushButton[syncActionState=\"conflict\"] {"
        "    background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #B45309, stop:1 #78350F);"
        "    border: 1px solid #D97706; color: #FFFFFF; border-radius: 6px; font-weight: bold; font-size: 11px; padding: 2px 8px;"
        "}"
        "QPushButton[syncActionState=\"conflict\"]:hover {"
        "    background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #D97706, stop:1 #92400E); border: 1px solid #FBBF24; color: #FFFFFF;"
        "}"
        "QPushButton[syncActionState=\"conflict\"]:pressed { background: #F59E0B; color: #0F172A; border: 1px solid #B45309; }"
        "QPushButton[syncActionState=\"conflict\"]:focus { border: 1.5px solid #FBBF24; outline: none; }"
        "QPushButton[syncActionState=\"upload\"] {"
        "    background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #1D4ED8, stop:1 #1E3A8A);"
        "    border: 1px solid #3B82F6; color: #FFFFFF; border-radius: 6px; font-weight: bold; font-size: 11px; padding: 2px 8px;"
        "}"
        "QPushButton[syncActionState=\"upload\"]:hover {"
        "    background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #2563EB, stop:1 #1D4ED8); border: 1px solid #60A5FA; color: #FFFFFF;"
        "}"
        "QPushButton[syncActionState=\"upload\"]:pressed { background: #1E40AF; color: #FFFFFF; border: 1px solid #60A5FA; }"
        "QPushButton[syncActionState=\"upload\"]:focus { border: 1.5px solid #93C5FD; outline: none; }"
        "QPushButton[syncActionState=\"download\"] {"
        "    background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #0369A1, stop:1 #075985);"
        "    border: 1px solid #38BDF8; color: #FFFFFF; border-radius: 6px; font-weight: bold; font-size: 11px; padding: 2px 8px;"
        "}"
        "QPushButton[syncActionState=\"download\"]:hover {"
        "    background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #0284C7, stop:1 #0369A1); border: 1px solid #7DD3FC; color: #FFFFFF;"
        "}"
        "QPushButton[syncActionState=\"download\"]:pressed { background: #0C4A6E; color: #FFFFFF; border: 1px solid #38BDF8; }"
        "QPushButton[syncActionState=\"download\"]:focus { border: 1.5px solid #7DD3FC; outline: none; }"
        "QPushButton[syncActionState=\"default\"] {"
        "    background: %5; border: 1px solid %2; color: %6; border-radius: 6px; font-weight: bold; font-size: 11px; padding: 2px 8px;"
        "}"
        "QPushButton[syncActionState=\"default\"]:hover { background: %7; border: 1px solid %3; color: %6; }"
        "QPushButton[syncActionState=\"default\"]:focus { border: 1.5px solid %3; outline: none; }"
    ).arg(
        pal.card,
        pal.border,
        pal.accent,
        pal.textSecondary,
        pal.buttonBg,
        pal.textPrimary,
        pal.itemHover,
        pal.is_light ? QStringLiteral("#047857") : QStringLiteral("#10B981")
    );

    setProperty("_stormDialogThemed", true);
    StormDesign::SetStyleSheetIfChanged(this, base_style + QStringLiteral("\n") + custom_style);
}

void StormSaveSyncDialog::StartHostServer() {
    m_tcp_server = new QTcpServer(this);
    connect(m_tcp_server, &QTcpServer::newConnection, this, &StormSaveSyncDialog::OnNewTcpConnection);

    m_available_ips.clear();

    for (const auto& iface : QNetworkInterface::allInterfaces()) {
        if (!(iface.flags() & QNetworkInterface::IsUp) ||
            (iface.flags() & QNetworkInterface::IsLoopBack)) {
            continue;
        }

        const QString iface_name = iface.name().toLower();
        const QString human_name = iface.humanReadableName().toLower();

        bool is_virtual = iface_name.contains(QStringLiteral("vethernet")) ||
                          iface_name.contains(QStringLiteral("virtual")) ||
                          iface_name.contains(QStringLiteral("vmware")) ||
                          iface_name.contains(QStringLiteral("virtualbox")) ||
                          iface_name.contains(QStringLiteral("wsl")) ||
                          iface_name.contains(QStringLiteral("bluetooth")) ||
                          iface_name.contains(QStringLiteral("loopback")) ||
                          iface_name.contains(QStringLiteral("adguard")) ||
                          human_name.contains(QStringLiteral("vethernet")) ||
                          human_name.contains(QStringLiteral("virtual")) ||
                          human_name.contains(QStringLiteral("vmware")) ||
                          human_name.contains(QStringLiteral("virtualbox")) ||
                          human_name.contains(QStringLiteral("wsl")) ||
                          human_name.contains(QStringLiteral("bluetooth")) ||
                          human_name.contains(QStringLiteral("hyper-v")) ||
                          human_name.contains(QStringLiteral("adguard"));

        for (const auto& entry : iface.addressEntries()) {
            const auto ip = entry.ip();
            if (ip.protocol() == QAbstractSocket::IPv4Protocol && !ip.isLoopback()) {
                const QString ip_str = ip.toString();
                if (ip_str.startsWith(QStringLiteral("127.")) || ip_str.startsWith(QStringLiteral("169.254."))) {
                    continue;
                }

                int score = 10;
                if (ip_str.startsWith(QStringLiteral("192.168."))) {
                    score = is_virtual ? 30 : 100;
                } else if (ip_str.startsWith(QStringLiteral("10."))) {
                    score = is_virtual ? 20 : 80;
                } else if (ip_str.startsWith(QStringLiteral("172."))) {
                    score = is_virtual ? 15 : 60;
                } else if (ip_str.startsWith(QStringLiteral("100."))) {
                    score = 70; // Tailscale / CGNAT VPN
                }

                AvailableIpInfo info;
                info.ip = ip_str;
                info.name = QStringLiteral("%1 (%2)").arg(ip_str, iface.humanReadableName());
                info.score = score;
                m_available_ips.push_back(info);
            }
        }
    }

    std::sort(m_available_ips.begin(), m_available_ips.end(), [](const AvailableIpInfo& a, const AvailableIpInfo& b) {
        return a.score > b.score;
    });

    if (!m_available_ips.empty()) {
        m_local_ip = m_available_ips[0].ip;
    } else {
        m_local_ip = QStringLiteral("127.0.0.1");
    }

    m_local_port = 28443;
    if (!m_tcp_server->listen(QHostAddress::AnyIPv4, m_local_port)) {
        m_local_port = 28445;
        m_tcp_server->listen(QHostAddress::AnyIPv4, m_local_port);
    }

    if (m_local_session_token.isEmpty()) {
        m_local_session_token = GenerateSessionToken();
    }
    m_local_public_key = GenerateConnectionKey(QHostAddress(m_local_ip), m_local_port);
    m_local_key = GenerateConnectionKey(QHostAddress(m_local_ip), m_local_port, m_local_session_token);
    m_local_key_label->setText(tr("Ключ: %1 (%2:%3)").arg(m_local_key, m_local_ip).arg(m_local_port));

    // Start UDP broadcast listener
    m_udp_socket = new QUdpSocket(this);
    m_udp_socket->bind(QHostAddress::AnyIPv4, 28444, QUdpSocket::ShareAddress | QUdpSocket::ReuseAddressHint);
    connect(m_udp_socket, &QUdpSocket::readyRead, this, &StormSaveSyncDialog::OnUdpSocketReadyRead);
}

void StormSaveSyncDialog::StopHostServer() {
    if (m_tcp_server) {
        m_tcp_server->close();
        delete m_tcp_server;
        m_tcp_server = nullptr;
    }
    if (m_udp_socket) {
        m_udp_socket->close();
        delete m_udp_socket;
        m_udp_socket = nullptr;
    }
}

void StormSaveSyncDialog::OnNewTcpConnection() {
    while (m_tcp_server && m_tcp_server->hasPendingConnections()) {
        auto* socket = m_tcp_server->nextPendingConnection();
        connect(socket, &QTcpSocket::readyRead, this, &StormSaveSyncDialog::OnTcpSocketReadyRead);
        connect(socket, &QTcpSocket::disconnected, this, &StormSaveSyncDialog::OnTcpSocketDisconnected);
    }
}

void StormSaveSyncDialog::OnTcpSocketReadyRead() {
    auto* socket = qobject_cast<QTcpSocket*>(sender());
    if (!socket) return;

    auto send_response = [socket](int status_code, const QString& content_type, const QByteArray& body) {
        const char* reason = status_code == 200 ? "OK" : status_code == 400 ? "Bad Request"
            : status_code == 401 ? "Unauthorized" : status_code == 403 ? "Forbidden"
            : status_code == 404 ? "Not Found" : status_code == 405 ? "Method Not Allowed"
            : status_code == 413 ? "Payload Too Large" : status_code == 431 ? "Request Header Fields Too Large"
            : status_code == 500 ? "Internal Server Error" : "Error";
        QByteArray resp;
        resp.append(QString::asprintf("HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %lld\r\nConnection: close\r\n\r\n",
                                      status_code, reason, content_type.toUtf8().constData(), static_cast<long long>(body.size())).toUtf8());
        resp.append(body);
        socket->write(resp);
        socket->flush();
        socket->disconnectFromHost();
    };

    auto finish_upload = [this, socket, &send_response]() {
        auto* ul_file = socket->findChild<QFile*>(QStringLiteral("ul_file"));
        const QString ul_zip = socket->property("ul_zip").toString();
        const QString title_id = socket->property("ul_title").toString();
        socket->setProperty("ul_active", false);
        if (ul_file) { ul_file->close(); ul_file->deleteLater(); }
        const bool ok = ExtractZipSafely(ul_zip, GetLocalSaveDirForTitle(title_id));
        QFile::remove(ul_zip);
        if (ok) {
            ScanLocalSaves();
            PopulateTable();
            send_response(200, QStringLiteral("application/json"), "{\"status\":\"ok\"}");
        } else {
            send_response(500, QStringLiteral("text/plain"), "Failed to extract save");
        }
    };

    if (socket->property("ul_active").toBool()) {
        auto* ul_file = socket->findChild<QFile*>(QStringLiteral("ul_file"));
        if (!ul_file) { socket->disconnectFromHost(); return; }
        const qint64 expected = socket->property("ul_expected").toLongLong();
        qint64 received = socket->property("ul_received").toLongLong();
        char buf[65536];
        while (socket->bytesAvailable() > 0 && received < expected) {
            const qint64 n = socket->read(buf, std::min<qint64>(sizeof(buf), expected - received));
            if (n <= 0) break;
            ul_file->write(buf, n);
            received += n;
        }
        socket->setProperty("ul_received", received);
        if (received >= expected) finish_upload();
        return;
    }

    QByteArray socket_data = socket->property("tcp_buf").toByteArray();
    if (socket_data.size() < 65536) socket_data.append(socket->read(65536 - socket_data.size()));
    socket->setProperty("tcp_buf", socket_data);

    const int header_end = socket_data.indexOf("\r\n\r\n");
    if (header_end == -1) { if (socket_data.size() >= 65536) { socket->setProperty("tcp_buf", QByteArray()); send_response(431, QStringLiteral("text/plain"), "Headers too large"); } return; }

    const QStringList header_lines = QString::fromUtf8(socket_data.left(header_end)).split(QStringLiteral("\r\n"));
    if (header_lines.isEmpty()) return;
    const QStringList parts = header_lines[0].split(QLatin1Char(' '));
    if (parts.size() < 2) return;

    qint64 content_length = 0;
    bool bad_content_length = false;
    QString supplied_token;
    for (int i = 1; i < header_lines.size(); ++i) {
        const int colon = header_lines[i].indexOf(QLatin1Char(':'));
        if (colon == -1) continue;
        const QString hkey = header_lines[i].left(colon).trimmed().toLower();
        const QString hval = header_lines[i].mid(colon + 1).trimmed();
        if (hkey == QStringLiteral("content-length")) {
            bool ok = false;
            content_length = hval.toLongLong(&ok);
            if (!ok || content_length < 0) bad_content_length = true;
        } else if (hkey == QStringLiteral("x-storm-sync-token")) {
            supplied_token = hval;
        } else if (hkey == QStringLiteral("authorization") &&
                   hval.startsWith(QStringLiteral("Bearer "), Qt::CaseInsensitive)) {
            if (supplied_token.isEmpty()) supplied_token = hval.mid(7).trimmed();
        }
    }
    if (bad_content_length) { socket->setProperty("tcp_buf", QByteArray()); send_response(400, QStringLiteral("text/plain"), "Invalid Content-Length"); return; }

    const QString method = parts[0];
    const QUrl url(QStringLiteral("http://localhost") + parts[1]);
    const QString path = url.path();
    const QUrlQuery query(url);

    if (supplied_token.isEmpty()) {
        supplied_token = query.queryItemValue(QStringLiteral("token"));
    }
    if (!IsPrivateLanIpv4(socket->peerAddress())) {
        socket->setProperty("tcp_buf", QByteArray());
        send_response(403, QStringLiteral("text/plain"), "LAN peers only");
        return;
    }
    if (!ConstantTimeTokenEquals(supplied_token, m_local_session_token)) {
        socket->setProperty("tcp_buf", QByteArray());
        send_response(401, QStringLiteral("text/plain"), "Unauthorized: invalid session PIN");
        return;
    }

    if (method == QStringLiteral("POST") && path == QStringLiteral("/api/save/upload")) {
        const QString title_id = query.queryItemValue(QStringLiteral("title_id"));
        if (!IsValidTitleId(title_id)) { send_response(400, QStringLiteral("text/plain"), "Invalid title_id"); return; }
        constexpr qint64 kMaxUploadBytes = 512LL * 1024 * 1024;
        if (content_length <= 0 || content_length > kMaxUploadBytes) { socket->setProperty("tcp_buf", QByteArray()); send_response(content_length <= 0 ? 400 : 413, QStringLiteral("text/plain"), "Invalid Content-Length"); return; }
        const QString temp_zip = MakeUniqueTempZipPath(QStringLiteral("storm_save_ul"), title_id);
        auto* ul_file = new QFile(temp_zip, socket);
        ul_file->setObjectName(QStringLiteral("ul_file"));
        if (!ul_file->open(QIODevice::WriteOnly)) {
            send_response(500, QStringLiteral("text/plain"), "Failed to open temp zip");
            return;
        }
        socket->setProperty("tcp_buf", QByteArray());
        const QByteArray initial_body = socket_data.mid(header_end + 4);
        qint64 received = std::min<qint64>(initial_body.size(), content_length);
        if (received > 0) ul_file->write(initial_body.constData(), received);
        char buf[65536];
        while (socket->bytesAvailable() > 0 && received < content_length) {
            const qint64 n = socket->read(buf, std::min<qint64>(sizeof(buf), content_length - received));
            if (n <= 0) break;
            ul_file->write(buf, n);
            received += n;
        }
        socket->setProperty("ul_active", true);
        socket->setProperty("ul_zip", temp_zip);
        socket->setProperty("ul_title", title_id);
        socket->setProperty("ul_expected", content_length);
        socket->setProperty("ul_received", received);
        if (received >= content_length) finish_upload();
        return;
    }

    constexpr qint64 kMaxBodyBytes = 16LL * 1024 * 1024;
    if (content_length < 0 || content_length > kMaxBodyBytes) { socket->setProperty("tcp_buf", QByteArray()); send_response(content_length < 0 ? 400 : 413, QStringLiteral("text/plain"), "Payload too large"); return; }
    while (socket->bytesAvailable() > 0 && socket_data.size() < header_end + 4 + content_length) {
        socket_data.append(socket->read(header_end + 4 + content_length - socket_data.size()));
    }
    if (socket_data.size() < header_end + 4 + content_length) {
        socket->setProperty("tcp_buf", socket_data);
        return;
    }
    socket->setProperty("tcp_buf", QByteArray());

    if (method == QStringLiteral("GET") && path == QStringLiteral("/api/status")) {
        const QHostAddress peer_addr = socket->peerAddress();
        bool peer_ok = false;
        const quint32 peer_ipv4 = peer_addr.toIPv4Address(&peer_ok);
        const QString peer_ip = peer_ok ? QHostAddress(peer_ipv4).toString() : QString{};
        const QString client_token = query.queryItemValue(QStringLiteral("client_token")).trimmed().toUpper();
        static const QRegularExpression token_re(QStringLiteral(R"(^[0-9A-F]{8,64}$)"));
        if (!peer_ip.isEmpty() && IsPrivateLanIpv4(peer_addr) && token_re.match(client_token).hasMatch()) {
            quint16 c_port = query.queryItemValue(QStringLiteral("client_port")).toUShort();
            if (c_port < 1024) c_port = 28443;
            const QString raw_name = query.queryItemValue(QStringLiteral("client_name"));
            const QString c_name = raw_name.isEmpty() ? tr("Удалённое устройство") : QUrl::fromPercentEncoding(raw_name.toUtf8());
            m_connected_remote_ip = peer_ip;
            m_connected_remote_port = c_port;
            m_remote_session_token = client_token;
            m_remote_device_name = c_name;
            m_is_connected = true;
            m_connection_status_label->setText(
                tr("Подключено: %1 [%2:%3]").arg(m_remote_device_name, m_connected_remote_ip).arg(m_connected_remote_port));
            m_connection_status_label->setStyleSheet(QStringLiteral("font-size: 11px; color: %1; padding-left: 4px; font-weight: bold;").arg(StormTheme::GetThemePalette().is_light ? QStringLiteral("#047857") : QStringLiteral("#10B981")));
            m_connect_btn->setText(tr("Отключить"));
            QTimer::singleShot(150, this, [this]() {
                ScanLocalSaves();
                FetchRemoteSaves();
                if (m_auto_sync_check && m_auto_sync_check->isChecked()) {
                    QTimer::singleShot(500, this, [this]() {
                        OnSyncAllClicked();
                    });
                }
            });
        }

        QJsonObject obj;
        obj[QStringLiteral("status")] = QStringLiteral("ok");
        obj[QStringLiteral("device_name")] = QHostInfo::localHostName();
        obj[QStringLiteral("platform")] = QStringLiteral("windows");
        obj[QStringLiteral("version")] = QString::fromUtf8(Common::g_build_version);
        send_response(200, QStringLiteral("application/json"), QJsonDocument(obj).toJson(QJsonDocument::Compact));
        return;
    }

    if (method == QStringLiteral("GET") && path == QStringLiteral("/api/saves")) {
        ScanLocalSaves();
        QJsonArray arr;
        for (const auto& item : m_items) {
            if (!item.has_local) continue;
            QJsonObject obj;
            obj[QStringLiteral("title_id")] = item.title_id;
            obj[QStringLiteral("title_name")] = item.title_name;
            obj[QStringLiteral("timestamp")] = item.local_timestamp;
            obj[QStringLiteral("date_str")] = item.local_date_str;
            obj[QStringLiteral("size_bytes")] = item.local_size_bytes;
            obj[QStringLiteral("file_count")] = item.local_file_count;
            arr.append(obj);
        }
        send_response(200, QStringLiteral("application/json"), QJsonDocument(arr).toJson(QJsonDocument::Compact));
        return;
    }

    if (method == QStringLiteral("GET") && path == QStringLiteral("/api/save/download")) {
        const QString title_id = query.queryItemValue(QStringLiteral("title_id"));
        if (!IsValidTitleId(title_id)) { send_response(400, QStringLiteral("text/plain"), "Invalid title_id"); return; }

        const auto save_dir = GetLocalSaveDirForTitle(title_id);
        std::error_code ec;
        if (!std::filesystem::exists(save_dir, ec)) { send_response(404, QStringLiteral("text/plain"), "Save not found"); return; }

        const QString temp_zip = MakeUniqueTempZipPath(QStringLiteral("storm_save_dl"), title_id);
        if (!QtCommon::Compress::compressDir(temp_zip, QString::fromStdString(save_dir.string()))) {
            send_response(500, QStringLiteral("text/plain"), "Failed to compress save");
            return;
        }

        QFile zip_file(temp_zip);
        if (zip_file.open(QIODevice::ReadOnly)) {
            const qint64 zip_size = zip_file.size();
            socket->write(QString::asprintf(
                "HTTP/1.1 200 OK\r\nContent-Type: application/zip\r\nContent-Length: %lld\r\nConnection: close\r\n\r\n",
                static_cast<long long>(zip_size)).toUtf8());
            char buf[65536];
            while (!zip_file.atEnd()) {
                const qint64 n = zip_file.read(buf, sizeof(buf));
                if (n <= 0) break;
                socket->write(buf, n);
            }
            zip_file.close();
            QFile::remove(temp_zip);
            socket->flush();
            socket->disconnectFromHost();
        } else {
            QFile::remove(temp_zip);
            send_response(500, QStringLiteral("text/plain"), "Failed to read zip");
        }
        return;
    }

    if (method == QStringLiteral("POST") && path == QStringLiteral("/api/save/backup")) {
        const QString title_id = query.queryItemValue(QStringLiteral("title_id"));
        if (IsValidTitleId(title_id)) {
            BackupLocalSave(title_id);
            send_response(200, QStringLiteral("application/json"), "{\"status\":\"ok\"}");
            return;
        }
        send_response(400, QStringLiteral("text/plain"), "Invalid title_id");
        return;
    }

    send_response(404, QStringLiteral("text/plain"), "Not Found");
}

void StormSaveSyncDialog::OnTcpSocketDisconnected() {
    auto* socket = qobject_cast<QTcpSocket*>(sender());
    if (socket) {
        if (socket->property("ul_active").toBool()) {
            if (auto* ul_file = socket->findChild<QFile*>(QStringLiteral("ul_file"))) ul_file->close();
            const QString ul_zip = socket->property("ul_zip").toString();
            if (!ul_zip.isEmpty()) QFile::remove(ul_zip);
        }
        socket->deleteLater();
    }
}

void StormSaveSyncDialog::OnUdpSocketReadyRead() {
    while (m_udp_socket && m_udp_socket->hasPendingDatagrams()) {
        QByteArray datagram;
        datagram.resize(static_cast<qsizetype>(m_udp_socket->pendingDatagramSize()));
        QHostAddress sender_ip;
        quint16 sender_port{0};
        m_udp_socket->readDatagram(datagram.data(), datagram.size(), &sender_ip, &sender_port);

        const QString msg = QString::fromUtf8(datagram).trimmed();
        if (msg == QStringLiteral("STORM_SYNC_DISCOVER")) {
            // Announce public address key only (never broadcast the secret session PIN over UDP)
            const QString reply = QStringLiteral("STORM_SYNC_ANNOUNCE:%1:%2:Windows")
                                      .arg(m_local_public_key, QHostInfo::localHostName());
            m_udp_socket->writeDatagram(reply.toUtf8(), sender_ip, sender_port);
        } else if (msg.startsWith(QStringLiteral("STORM_SYNC_ANNOUNCE:"))) {
            const QString rest = msg.mid(20);
            const QStringList tokens = rest.split(QLatin1Char(':'));
            if (!tokens.isEmpty()) {
                const QString remote_key = tokens[0].trimmed();
                if (!remote_key.isEmpty() && remote_key != m_local_key && remote_key != m_local_public_key) {
                    const QString dev_name = tokens.size() >= 2 ? tokens[1].trimmed() : tr("Устройство");
                    const QString platform = tokens.size() >= 3 ? tokens[2].trimmed() : QStringLiteral("Node");

                    const QString label = QStringLiteral("%1 (%2) - %3").arg(dev_name, platform, remote_key);
                    if (!m_discovered_devices.contains(remote_key)) {
                        m_discovered_devices.insert(remote_key, dev_name);
                        m_discovered_combo->addItem(label, remote_key);
                        m_discovered_combo->setItemText(
                            0, tr("Обнаруженные устройства в сети (%1)").arg(m_discovered_devices.size()));
                    }
                }
            }
        }
    }
}

void StormSaveSyncDialog::BroadcastDiscovery() {
    if (!m_udp_socket) return;
    const QByteArray ping = "STORM_SYNC_DISCOVER";
    for (const auto& iface : QNetworkInterface::allInterfaces()) {
        if (!iface.flags().testFlag(QNetworkInterface::IsUp) ||
            iface.flags().testFlag(QNetworkInterface::IsLoopBack)) {
            continue;
        }
        for (const auto& entry : iface.addressEntries()) {
            const QHostAddress bcast = entry.broadcast();
            if (!bcast.isNull() && bcast.protocol() == QAbstractSocket::IPv4Protocol) {
                m_udp_socket->writeDatagram(ping, bcast, 28444);
            }
        }
    }
    m_udp_socket->writeDatagram(ping, QHostAddress::Broadcast, 28444);
    m_status_label->setText(tr("Выполняется поиск устройств в локальной сети..."));
}

void StormSaveSyncDialog::OnSearchDevicesClicked() {
    m_search_btn->setEnabled(false);
    m_search_btn->setText(tr("Поиск в сети..."));
    m_status_label->setText(tr("Поиск устройств STORM SWITCH в локальной сети..."));
    BroadcastDiscovery();

    QTimer::singleShot(3000, this, [this]() {
        if (!m_search_btn) return;
        m_search_btn->setEnabled(true);
        m_search_btn->setText(tr("Поиск в сети"));
        if (m_discovered_devices.isEmpty()) {
            m_status_label->setText(tr("Устройства не найдены. Убедитесь, что оба устройства находятся в одной сети Wi-Fi."));
        } else {
            m_status_label->setText(tr("Поиск завершён. Найдено устройств: %1").arg(m_discovered_devices.size()));
        }
    });
}

void StormSaveSyncDialog::OnDiscoveredDeviceSelected(int index) {
    if (index <= 0) return;
    const QString key = m_discovered_combo->itemData(index).toString();
    if (!key.isEmpty()) {
        m_remote_key_edit->setText(key);
        OnConnectClicked();
    }
}

void StormSaveSyncDialog::OnCopyKeyClicked() {
    QClipboard* clipboard = QApplication::clipboard();
    if (clipboard) {
        clipboard->setText(m_local_key);
        m_status_label->setText(tr("Ключ скопирован в буфер обмена: %1").arg(m_local_key));
    }
}

void StormSaveSyncDialog::OnConnectClicked() {
    if (m_is_connected) {
        m_is_connected = false;
        m_connected_remote_ip.clear();
        m_remote_session_token.clear();
        m_remote_device_name.clear();
        m_connection_status_label->setText(
            tr("Статус: не подключено к удалённому устройству. Введите ключ или выберите устройство из списка."));
        m_connection_status_label->setStyleSheet(QStringLiteral("font-size: 11px; color: %1; padding-left: 4px;").arg(StormTheme::GetThemePalette().textPrimary));
        m_connect_btn->setText(tr("Подключить"));
        for (auto& it : m_items) {
            it.has_remote = false;
            it.remote_timestamp = 0;
            it.remote_size_bytes = 0;
            it.remote_file_count = 0;
            it.remote_date_str.clear();
        }
        UpdateComparisonList();
        PopulateTable();
        m_status_label->setText(tr("Отключено от удалённого устройства"));
        return;
    }

    const QString input = m_remote_key_edit->text().trimmed();
    if (input.isEmpty()) {
        QMessageBox::warning(this, tr("Подключение"), tr("Пожалуйста, введите ключ подключения или IP:порт."));
        return;
    }

    QString ip;
    quint16 port = 28443;
    QString remote_token;
    if (!ParseConnectionKey(input, ip, port, &remote_token)) {
        QMessageBox::warning(this, tr("Неверный ключ"),
                             tr("Не удалось распознать ключ подключения. Проверьте формат."));
        return;
    }
    if (!IsPrivateLanIpv4(QHostAddress(ip))) {
        QMessageBox::warning(this, tr("Безопасность сети"),
                             tr("Подключение LAN Save Sync разрешено только к локальным адресам (Wi-Fi / LAN / VPN)."));
        return;
    }
    if (remote_token.isEmpty()) {
        bool pin_ok = false;
        remote_token = QInputDialog::getText(
            this, tr("PIN-код сопряжения"),
            tr("Введите PIN-код сессии (последний блок ключа STORM-...-PIN) с удалённого устройства %1:%2:").arg(ip).arg(port),
            QLineEdit::Normal, QString{}, &pin_ok).trimmed().toUpper();
        if (!pin_ok || remote_token.size() < 8) {
            return;
        }
    }

    bool is_self = (ip == m_local_ip || ip == QStringLiteral("127.0.0.1") || ip == QStringLiteral("localhost")) && (port == m_local_port);
    for (const auto& avail : m_available_ips) {
        if (ip == avail.ip && port == m_local_port) {
            is_self = true;
            break;
        }
    }
    if (is_self) {
        QMessageBox::warning(this, tr("Подключение"),
            tr("Вы ввели ключ этого же устройства.\n"
               "Для синхронизации сохранений необходимо ввести ключ второго устройства (например, со смартфона Android или другого ПК)."));
        return;
    }

    m_connected_remote_ip = ip;
    m_connected_remote_port = port;
    m_remote_session_token = remote_token;

    m_connection_status_label->setText(
        tr("Подключение к %1:%2...").arg(m_connected_remote_ip).arg(m_connected_remote_port));

    const QString my_name = QHostInfo::localHostName();
    const QUrl url(QStringLiteral("http://%1:%2/api/status?client_port=%3&client_name=%4&client_token=%5")
                       .arg(ip)
                       .arg(port)
                       .arg(m_local_port)
                       .arg(QString::fromUtf8(QUrl::toPercentEncoding(my_name)))
                       .arg(m_local_session_token));
    QNetworkRequest req(url);
    req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("STORM-SWITCH-SYNC/%1").arg(QString::fromUtf8(Common::g_build_version)));
    req.setRawHeader("Authorization", QStringLiteral("Bearer %1").arg(m_remote_session_token).toUtf8());
    req.setRawHeader("X-Storm-Sync-Token", m_remote_session_token.toUtf8());

    auto* reply = m_network_mgr->get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        reply->deleteLater();
        if (reply->error() == QNetworkReply::NoError) {
            const auto doc = QJsonDocument::fromJson(reply->readAll());
            if (doc.isObject()) {
                const auto obj = doc.object();
                m_remote_device_name = obj[QStringLiteral("device_name")].toString();
                const QString platform = obj[QStringLiteral("platform")].toString();
                m_is_connected = true;
                m_connection_status_label->setText(
                    tr("Подключено: %1 (%2) [%3:%4]")
                        .arg(m_remote_device_name, platform, m_connected_remote_ip)
                        .arg(m_connected_remote_port));
                m_connection_status_label->setStyleSheet(QStringLiteral("font-size: 11px; color: %1; padding-left: 4px; font-weight: bold;").arg(StormTheme::GetThemePalette().is_light ? QStringLiteral("#047857") : QStringLiteral("#10B981")));
                m_connect_btn->setText(tr("Отключить"));
                m_status_label->setText(tr("Успешно подключено к удалённому узлу"));
                FetchRemoteSaves();
                return;
            }
        }
        m_is_connected = false;
        m_connect_btn->setText(tr("Подключить"));
        m_connection_status_label->setStyleSheet(QStringLiteral("font-size: 11px; color: %1; padding-left: 4px; font-weight: bold;").arg(StormTheme::GetThemePalette().is_light ? QStringLiteral("#B91C1C") : QStringLiteral("#EF4444")));
        m_connection_status_label->setText(
            tr("Ошибка подключения к %1:%2").arg(m_connected_remote_ip).arg(m_connected_remote_port));
        QMessageBox::critical(this, tr("Ошибка подключения"),
                              tr("Не удалось соединиться с удалённым устройством (%1:%2).\n\n"
                                 "Рекомендации по устранению:\n"
                                 "• Убедитесь, что приложение STORM SWITCH открыто на удалённом устройстве и в нём запущен диалог синхронизации STORM SAVE SYNC.\n"
                                 "• Проверьте, что устройства подключены к одной сети Wi-Fi (или используется VPN / Tailscale / ZeroTier).\n"
                                 "• Проверьте, не блокирует ли брандмауэр Windows входящие подключения для порта %2.")
                                  .arg(m_connected_remote_ip)
                                  .arg(m_connected_remote_port));
    });
}

void StormSaveSyncDialog::ScanLocalSaves() {
    const auto root = GetLocalSaveRootDir();
    std::error_code ec;
    if (!std::filesystem::exists(root, ec)) {
        return;
    }

    for (const auto& user_entry : std::filesystem::directory_iterator(root, ec)) {
        if (!user_entry.is_directory()) continue;

        for (const auto& title_entry : std::filesystem::directory_iterator(user_entry.path(), ec)) {
            if (!title_entry.is_directory()) continue;

            const QString title_id = QString::fromStdString(title_entry.path().filename().string()).toUpper();
            if (title_id.size() != 16) continue;

            qint64 total_size = 0;
            int file_count = 0;
            auto latest_time = std::filesystem::file_time_type::min();

            for (const auto& file : std::filesystem::recursive_directory_iterator(title_entry.path(), ec)) {
                if (file.is_regular_file()) {
                    total_size += static_cast<qint64>(file.file_size());
                    file_count++;
                    const auto wt = file.last_write_time();
                    if (wt > latest_time) {
                        latest_time = wt;
                    }
                }
            }

            if (file_count == 0) continue;

            auto& item = m_items[title_id];
            item.title_id = title_id;
            item.has_local = true;
            item.local_size_bytes = total_size;
            item.local_file_count = file_count;

            // Timestamp conversion
            if (latest_time != std::filesystem::file_time_type::min()) {
                const auto sctp = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
                    latest_time - std::filesystem::file_time_type::clock::now() + std::chrono::system_clock::now());
                const auto time_t_val = std::chrono::system_clock::to_time_t(sctp);
                const QDateTime dt = QDateTime::fromSecsSinceEpoch(time_t_val);
                item.local_timestamp = static_cast<qint64>(time_t_val);
                item.local_date_str = FormatDateTime(dt);
            }

            if (item.title_name.isEmpty() || item.title_name == title_id) {
                item.title_name = ResolveGameTitle(title_id);
            }
        }
    }

    UpdateComparisonList();
}

void StormSaveSyncDialog::FetchRemoteSaves() {
    if (!m_is_connected) return;

    const QUrl url(QStringLiteral("http://%1:%2/api/saves")
                       .arg(m_connected_remote_ip)
                       .arg(m_connected_remote_port));
    QNetworkRequest req(url);
    req.setRawHeader("Authorization", QStringLiteral("Bearer %1").arg(m_remote_session_token).toUtf8());
    req.setRawHeader("X-Storm-Sync-Token", m_remote_session_token.toUtf8());
    auto* reply = m_network_mgr->get(req);

    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        reply->deleteLater();
        if (reply->error() == QNetworkReply::NoError) {
            const auto doc = QJsonDocument::fromJson(reply->readAll());
            if (doc.isArray()) {
                const auto arr = doc.array();

                // Clear previous remote markers
                for (auto& it : m_items) {
                    it.has_remote = false;
                    it.remote_timestamp = 0;
                    it.remote_size_bytes = 0;
                    it.remote_file_count = 0;
                    it.remote_date_str.clear();
                }

                for (const auto& val : arr) {
                    const auto obj = val.toObject();
                    const QString title_id = obj[QStringLiteral("title_id")].toString().toUpper();
                    if (title_id.isEmpty()) continue;

                    auto& item = m_items[title_id];
                    item.title_id = title_id;
                    item.has_remote = true;
                    item.remote_timestamp = obj[QStringLiteral("timestamp")].toInteger();
                    item.remote_date_str = obj[QStringLiteral("date_str")].toString();
                    item.remote_size_bytes = obj[QStringLiteral("size_bytes")].toInteger();
                    item.remote_file_count = obj[QStringLiteral("file_count")].toInt();
                    const QString remote_name = obj[QStringLiteral("title_name")].toString();
                    if (!remote_name.isEmpty() && remote_name != title_id) {
                        item.title_name = remote_name;
                    } else if (item.title_name.isEmpty() || item.title_name == title_id) {
                        item.title_name = ResolveGameTitle(title_id);
                    }
                }

                UpdateComparisonList();
                PopulateTable();
                m_status_label->setText(tr("Список удалённых сохранений успешно обновлён"));
            }
        }
    });
}

void StormSaveSyncDialog::UpdateComparisonList() {
    for (auto& item : m_items) {
        if (item.has_local && item.has_remote) {
            const qint64 diff = std::abs(item.local_timestamp - item.remote_timestamp);
            const bool size_and_count_match = (item.local_file_count == item.remote_file_count) &&
                                              (item.local_size_bytes == item.remote_size_bytes) &&
                                              (item.local_size_bytes > 0);
            if (size_and_count_match || (diff <= 180 && item.local_size_bytes == item.remote_size_bytes)) {
                item.status = StormSaveSyncStatus::Synchronized;
            } else {
                item.status = StormSaveSyncStatus::Conflict;
            }
        } else if (item.has_local) {
            item.status = StormSaveSyncStatus::LocalOnly;
        } else if (item.has_remote) {
            item.status = StormSaveSyncStatus::RemoteOnly;
        } else {
            item.status = StormSaveSyncStatus::Unknown;
        }
    }
}

void StormSaveSyncDialog::PopulateTable() {
    m_saves_table->setRowCount(0);

    int row = 0;
    QVector<StormSaveItem> sorted_items = m_items.values().toVector();
    std::sort(sorted_items.begin(), sorted_items.end(), [](const StormSaveItem& a, const StormSaveItem& b) {
        return a.title_name.localeAwareCompare(b.title_name) < 0;
    });
    for (const auto& item : sorted_items) {
        m_saves_table->insertRow(row);

        // Col 0: Name
        auto* name_item = new QTableWidgetItem(item.title_name);
        name_item->setData(Qt::UserRole, item.title_id);
        name_item->setToolTip(QStringLiteral("%1 [%2]").arg(item.title_name, item.title_id));
        m_saves_table->setItem(row, 0, name_item);

        // Col 1: Title ID
        auto* tid_item = new QTableWidgetItem(item.title_id);
        tid_item->setTextAlignment(Qt::AlignCenter);
        m_saves_table->setItem(row, 1, tid_item);

        // Col 2: Local Info
        const QString local_str = item.has_local
                                      ? QStringLiteral("%1 (%2)").arg(item.local_date_str, FormatSize(item.local_size_bytes))
                                      : tr("Отсутствует");
        auto* local_item = new QTableWidgetItem(local_str);
        local_item->setTextAlignment(Qt::AlignCenter);
        m_saves_table->setItem(row, 2, local_item);

        // Col 3: Remote Info
        const QString remote_str = item.has_remote
                                       ? QStringLiteral("%1 (%2)").arg(item.remote_date_str, FormatSize(item.remote_size_bytes))
                                       : tr("Отсутствует");
        auto* remote_item = new QTableWidgetItem(remote_str);
        remote_item->setTextAlignment(Qt::AlignCenter);
        m_saves_table->setItem(row, 3, remote_item);

        // Col 4: Status
        QString status_text;
        QColor status_color;
        switch (item.status) {
        case StormSaveSyncStatus::Synchronized:
            status_text = tr("Синхронизировано");
            status_color = QColor(16, 185, 129);
            break;
        case StormSaveSyncStatus::Conflict:
            status_text = tr("Конфликт сохранений");
            status_color = QColor(245, 158, 11);
            break;
        case StormSaveSyncStatus::LocalOnly:
            status_text = tr("Только локально");
            status_color = QColor(59, 130, 246);
            break;
        case StormSaveSyncStatus::RemoteOnly:
            status_text = tr("Только на удалённом");
            status_color = QColor(139, 92, 246);
            break;
        default:
            status_text = tr("Неизвестно");
            status_color = QColor(148, 163, 184);
            break;
        }
        auto* st_item = new QTableWidgetItem(status_text);
        st_item->setTextAlignment(Qt::AlignCenter);
        st_item->setForeground(status_color);
        m_saves_table->setItem(row, 4, st_item);

        // Col 5: Action Button in styled container
        auto* container = new QWidget(this);
        auto* c_layout = new QHBoxLayout(container);
        c_layout->setContentsMargins(6, 4, 6, 4);
        c_layout->setSpacing(0);

        auto* action_btn = new QPushButton(container);
        action_btn->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        action_btn->setMinimumHeight(28);
        action_btn->setCursor(Qt::PointingHandCursor);

        QString btn_text;
        QString btn_state;
        bool btn_enabled = true;

        switch (item.status) {
        case StormSaveSyncStatus::Synchronized:
            btn_text = tr("Синхронизировано");
            action_btn->setIcon(MakeDialogVectorIcon(DialogIcon::Check, QColor(16, 185, 129), 14));
            btn_state = QStringLiteral("synced");
            btn_enabled = false;
            break;
        case StormSaveSyncStatus::Conflict:
            btn_text = tr("Разрешить конфликт");
            action_btn->setIcon(MakeDialogVectorIcon(DialogIcon::Warning, Qt::white, 14));
            btn_state = QStringLiteral("conflict");
            break;
        case StormSaveSyncStatus::LocalOnly:
            btn_text = tr("Отправить");
            action_btn->setIcon(MakeDialogVectorIcon(DialogIcon::Upload, Qt::white, 14));
            btn_state = QStringLiteral("upload");
            break;
        case StormSaveSyncStatus::RemoteOnly:
            btn_text = tr("Скачать");
            action_btn->setIcon(MakeDialogVectorIcon(DialogIcon::Download, Qt::white, 14));
            btn_state = QStringLiteral("download");
            break;
        default:
            btn_text = tr("Синхронизировать");
            btn_state = QStringLiteral("default");
            break;
        }

        action_btn->setText(btn_text);
        action_btn->setProperty("syncActionState", btn_state);
        action_btn->setEnabled(btn_enabled);



        const QString title_id = item.title_id;
        connect(action_btn, &QPushButton::clicked, this, [this, title_id]() {
            if (m_items.contains(title_id)) {
                SyncItem(m_items[title_id]);
            }
        });

        c_layout->addWidget(action_btn);
        m_saves_table->setCellWidget(row, 5, container);

        row++;
    }

    if (m_search_edit && !m_search_edit->text().isEmpty()) {
        OnSearchFilterChanged(m_search_edit->text());
    }
}

void StormSaveSyncDialog::OnSearchFilterChanged(const QString& text) {
    const QString query = text.trimmed().toLower();
    for (int r = 0; r < m_saves_table->rowCount(); ++r) {
        auto* name_item = m_saves_table->item(r, 0);
        auto* tid_item = m_saves_table->item(r, 1);
        auto* status_item = m_saves_table->item(r, 4);
        bool match = true;
        if (!query.isEmpty()) {
            const QString name_str = name_item ? name_item->text().toLower() : QString();
            const QString tid_str = tid_item ? tid_item->text().toLower() : QString();
            const QString st_str = status_item ? status_item->text().toLower() : QString();
            match = name_str.contains(query) || tid_str.contains(query) || st_str.contains(query);
        }
        m_saves_table->setRowHidden(r, !match);
    }
}

void StormSaveSyncDialog::OnTableItemDoubleClicked(int row, int column) {
    auto* item = m_saves_table->item(row, 0);
    if (!item) return;
    const QString title_id = item->data(Qt::UserRole).toString();
    if (m_items.contains(title_id)) {
        SyncItem(m_items[title_id]);
    }
}

void StormSaveSyncDialog::SyncItem(StormSaveItem& item) {
    if (!m_is_connected) {
        QMessageBox::warning(this, tr("Синхронизация"),
                             tr("Для синхронизации необходимо подключиться к удалённому устройству."));
        return;
    }

    if (item.status == StormSaveSyncStatus::Conflict) {
        const QString loc_p = QString::fromStdString(Common::FS::PathToUTF8String(GetLocalSaveDirForTitle(item.title_id)));
        const QString rem_p = QStringLiteral("nand/user/save/.../%1").arg(item.title_id);
        StormSaveConflictDialog dialog(this, item, QHostInfo::localHostName(), m_remote_device_name, loc_p, rem_p);
        if (dialog.exec() == QDialog::Accepted) {
            SyncItemWithAction(item, dialog.GetAction());
        }
    } else if (item.status == StormSaveSyncStatus::LocalOnly) {
        UploadLocalSave(item.title_id, [this](bool ok) {
            if (ok) {
                m_status_label->setText(tr("Сохранение успешно передано на удалённое устройство"));
                FetchRemoteSaves();
            }
        });
    } else if (item.status == StormSaveSyncStatus::RemoteOnly) {
        DownloadRemoteSave(item.title_id, [this](bool ok) {
            if (ok) {
                m_status_label->setText(tr("Сохранение успешно получено с удалённого устройства"));
                ScanLocalSaves();
                PopulateTable();
            }
        });
    } else if (item.status == StormSaveSyncStatus::Synchronized) {
        QMessageBox::information(this, tr("Синхронизация"),
                                 tr("Сохранения для данной игры уже полностью идентичны на обоих устройствах."));
    }
}

void StormSaveSyncDialog::SyncItemWithAction(StormSaveItem& item, StormConflictAction action) {
    switch (action) {
    case StormConflictAction::ReplaceCurrent:
        DownloadRemoteSave(item.title_id, [this](bool ok) {
            if (ok) {
                m_status_label->setText(tr("Текущее сохранение заменено на удалённое"));
                ScanLocalSaves();
                PopulateTable();
            }
        });
        break;
    case StormConflictAction::ReplaceRemote:
        UploadLocalSave(item.title_id, [this](bool ok) {
            if (ok) {
                m_status_label->setText(tr("Удалённое сохранение заменено на текущее"));
                FetchRemoteSaves();
            }
        });
        break;
    case StormConflictAction::KeepBoth:
        BackupLocalSave(item.title_id);
        BackupRemoteSave(item.title_id, [this, item](bool ok) {
            // After backup, download remote to synchronize active
            DownloadRemoteSave(item.title_id, [this](bool dl_ok) {
                if (dl_ok) {
                    m_status_label->setText(tr("Оба варианта сохранены, резервные копии созданы"));
                    ScanLocalSaves();
                    PopulateTable();
                }
            });
        });
        break;
    default:
        break;
    }
}

void StormSaveSyncDialog::DownloadRemoteSave(const QString& title_id, std::function<void(bool)> on_complete) {
    if (!m_is_connected || !IsValidTitleId(title_id)) {
        if (on_complete) on_complete(false);
        return;
    }
    m_progress_bar->setVisible(true);
    m_progress_bar->setValue(5);

    const QUrl url(QStringLiteral("http://%1:%2/api/save/download?title_id=%3")
                       .arg(m_connected_remote_ip).arg(m_connected_remote_port).arg(title_id));
    QNetworkRequest dl_req(url);
    dl_req.setRawHeader("Authorization", QStringLiteral("Bearer %1").arg(m_remote_session_token).toUtf8());
    dl_req.setRawHeader("X-Storm-Sync-Token", m_remote_session_token.toUtf8());
    auto* reply = m_network_mgr->get(dl_req);
    const QString temp_zip = MakeUniqueTempZipPath(QStringLiteral("storm_dl"), title_id);
    auto* dl_file = new QFile(temp_zip, reply);
    const bool opened = dl_file->open(QIODevice::WriteOnly);

    connect(reply, &QNetworkReply::readyRead, this, [reply, dl_file, opened]() {
        if (!opened) return;
        char buf[65536];
        while (reply->bytesAvailable() > 0) {
            const qint64 n = reply->read(buf, sizeof(buf));
            if (n <= 0) break;
            dl_file->write(buf, n);
        }
    });
    connect(reply, &QNetworkReply::downloadProgress, this, [this](qint64 received, qint64 total) {
        if (total > 0) m_progress_bar->setValue(std::clamp(static_cast<int>((received * 85) / total) + 5, 5, 95));
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, dl_file, opened, temp_zip, title_id, on_complete]() {
        reply->deleteLater();
        if (opened) dl_file->close();
        bool ok = false;
        if (opened && reply->error() == QNetworkReply::NoError) {
            ok = ExtractZipSafely(temp_zip, GetLocalSaveDirForTitle(title_id));
        }
        QFile::remove(temp_zip);
        m_progress_bar->setValue(ok ? 100 : 0);
        m_progress_bar->setVisible(false);
        if (!ok) {
            QMessageBox::critical(this, tr("Ошибка скачивания"),
                                  tr("Не удалось скачать сохранение для Title ID: %1").arg(title_id));
        }
        if (on_complete) on_complete(ok);
    });
}

void StormSaveSyncDialog::UploadLocalSave(const QString& title_id, std::function<void(bool)> on_complete) {
    if (!m_is_connected || !IsValidTitleId(title_id)) {
        if (on_complete) on_complete(false);
        return;
    }
    const auto save_dir = GetLocalSaveDirForTitle(title_id);
    std::error_code ec;
    if (!std::filesystem::exists(save_dir, ec)) { if (on_complete) on_complete(false); return; }

    m_progress_bar->setVisible(true);
    m_progress_bar->setValue(10);

    const QString temp_zip = MakeUniqueTempZipPath(QStringLiteral("storm_ul"), title_id);
    if (!QtCommon::Compress::compressDir(temp_zip, QString::fromStdString(save_dir.string()))) {
        m_progress_bar->setValue(0); m_progress_bar->setVisible(false);
        if (on_complete) on_complete(false);
        return;
    }
    auto* ul_file = new QFile(temp_zip);
    if (!ul_file->open(QIODevice::ReadOnly)) {
        delete ul_file; QFile::remove(temp_zip);
        m_progress_bar->setValue(0); m_progress_bar->setVisible(false);
        if (on_complete) on_complete(false);
        return;
    }
    m_progress_bar->setValue(30);
    const QUrl url(QStringLiteral("http://%1:%2/api/save/upload?title_id=%3")
                       .arg(m_connected_remote_ip).arg(m_connected_remote_port).arg(title_id));
    QNetworkRequest req(url);
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/zip"));
    req.setHeader(QNetworkRequest::ContentLengthHeader, ul_file->size());
    req.setRawHeader("Authorization", QStringLiteral("Bearer %1").arg(m_remote_session_token).toUtf8());
    req.setRawHeader("X-Storm-Sync-Token", m_remote_session_token.toUtf8());
    req.setRawHeader("Authorization", QStringLiteral("Bearer %1").arg(m_remote_session_token).toUtf8());
    req.setRawHeader("X-Storm-Sync-Token", m_remote_session_token.toUtf8());
    auto* reply = m_network_mgr->post(req, ul_file);
    ul_file->setParent(reply);

    connect(reply, &QNetworkReply::uploadProgress, this, [this](qint64 sent, qint64 total) {
        if (total > 0) m_progress_bar->setValue(std::clamp(static_cast<int>((sent * 65) / total) + 30, 30, 95));
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, ul_file, temp_zip, on_complete]() {
        ul_file->close();
        QFile::remove(temp_zip);
        reply->deleteLater();
        m_progress_bar->setValue(100);
        m_progress_bar->setVisible(false);
        if (on_complete) on_complete(reply->error() == QNetworkReply::NoError);
    });
}

void StormSaveSyncDialog::BackupLocalSave(const QString& title_id) {
    const auto save_dir = GetLocalSaveDirForTitle(title_id);
    std::error_code ec;
    if (!std::filesystem::exists(save_dir, ec)) return;

    const QString stamp = QDateTime::currentDateTime().toString(QStringLiteral("dd.MM.yyyy_HH-mm"));
    const auto backup_dir = save_dir.parent_path() / (title_id.toStdString() + "_backup_" + stamp.toStdString());
    std::filesystem::copy(save_dir, backup_dir,
                          std::filesystem::copy_options::recursive | std::filesystem::copy_options::overwrite_existing,
                          ec);
}

void StormSaveSyncDialog::BackupRemoteSave(const QString& title_id, std::function<void(bool)> on_complete) {
    if (!m_is_connected) {
        if (on_complete) on_complete(false);
        return;
    }

    const QUrl url(QStringLiteral("http://%1:%2/api/save/backup?title_id=%3")
                       .arg(m_connected_remote_ip)
                       .arg(m_connected_remote_port)
                       .arg(title_id));
    QNetworkRequest req(url);
    req.setRawHeader("Authorization", QStringLiteral("Bearer %1").arg(m_remote_session_token).toUtf8());
    req.setRawHeader("X-Storm-Sync-Token", m_remote_session_token.toUtf8());
    auto* reply = m_network_mgr->post(req, QByteArray());
    connect(reply, &QNetworkReply::finished, this, [reply, on_complete]() {
        reply->deleteLater();
        const bool success = (reply->error() == QNetworkReply::NoError);
        if (on_complete) on_complete(success);
    });
}

void StormSaveSyncDialog::OnSyncAllClicked() {
    if (!m_is_connected) {
        QMessageBox::warning(this, tr("Синхронизация"),
                             tr("Для синхронизации необходимо подключиться к удалённому устройству."));
        return;
    }

    m_sync_queue.clear();
    for (const auto& item : m_items) {
        if (item.status != StormSaveSyncStatus::Synchronized) {
            m_sync_queue.append(item.title_id);
        }
    }

    if (m_sync_queue.isEmpty()) {
        QMessageBox::information(this, tr("Синхронизация"), tr("Все сохранения уже полностью синхронизированы!"));
        return;
    }

    m_sync_total = m_sync_queue.size();
    if (m_sync_all_btn) m_sync_all_btn->setEnabled(false);
    if (m_progress_bar) {
        m_progress_bar->setVisible(true);
        m_progress_bar->setValue(5);
    }
    m_status_label->setText(tr("Синхронизация сохранений: 0 / %1...").arg(m_sync_total));

    ProcessNextSyncQueueItem();
}

void StormSaveSyncDialog::ProcessNextSyncQueueItem() {
    if (m_sync_queue.isEmpty()) {
        if (m_progress_bar) {
            m_progress_bar->setValue(100);
            m_progress_bar->setVisible(false);
        }
        if (m_sync_all_btn) m_sync_all_btn->setEnabled(true);
        m_status_label->setText(tr("Синхронизация всех сохранений успешно завершена!"));
        ScanLocalSaves();
        FetchRemoteSaves();
        return;
    }

    const QString title_id = m_sync_queue.takeFirst();
    const int done_count = m_sync_total - m_sync_queue.size();
    if (m_progress_bar && m_sync_total > 0) {
        int progress_val = (done_count * 100) / m_sync_total;
        m_progress_bar->setValue(std::clamp(progress_val, 5, 95));
    }

    if (!m_items.contains(title_id)) {
        ProcessNextSyncQueueItem();
        return;
    }

    auto& item = m_items[title_id];
    m_status_label->setText(tr("Синхронизация (%1/%2): %3...").arg(done_count).arg(m_sync_total).arg(item.title_name));

    if (item.status == StormSaveSyncStatus::LocalOnly) {
        UploadLocalSave(title_id, [this](bool) {
            ProcessNextSyncQueueItem();
        });
    } else if (item.status == StormSaveSyncStatus::RemoteOnly) {
        DownloadRemoteSave(title_id, [this](bool) {
            ProcessNextSyncQueueItem();
        });
    } else if (item.status == StormSaveSyncStatus::Conflict) {
        if (item.local_timestamp >= item.remote_timestamp) {
            BackupRemoteSave(title_id, [this, title_id](bool) {
                UploadLocalSave(title_id, [this](bool) {
                    ProcessNextSyncQueueItem();
                });
            });
        } else {
            BackupLocalSave(title_id);
            DownloadRemoteSave(title_id, [this](bool) {
                ProcessNextSyncQueueItem();
            });
        }
    } else {
        ProcessNextSyncQueueItem();
    }
}

void StormSaveSyncDialog::OnRefreshClicked() {
    ScanLocalSaves();
    if (m_is_connected) {
        FetchRemoteSaves();
    } else {
        PopulateTable();
    }
    BroadcastDiscovery();
}

void StormSaveSyncDialog::CreateAutoBackupForTitle(u64 title_id) {
    if (title_id == 0) return;
    const QString tid_str = QStringLiteral("%1").arg(title_id, 16, 16, QLatin1Char('0')).toUpper();
    const auto nand_dir = Common::FS::GetEdenPath(Common::FS::EdenPath::NANDDir);
    const auto save_root = nand_dir / "user" / "save" / "0000000000000000";

    std::error_code ec;
    if (!std::filesystem::exists(save_root, ec)) return;

    std::filesystem::path found_save_dir;
    for (const auto& user_entry : std::filesystem::directory_iterator(save_root, ec)) {
        if (!user_entry.is_directory()) continue;
        const auto candidate = user_entry.path() / tid_str.toStdString();
        if (std::filesystem::exists(candidate, ec) && !std::filesystem::is_empty(candidate, ec)) {
            found_save_dir = candidate;
            break;
        }
    }
    if (found_save_dir.empty()) return;

    const auto backups_root = nand_dir / "user" / "save_backups" / tid_str.toStdString();
    std::filesystem::create_directories(backups_root, ec);

    const QString stamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd_HH-mm-ss"));
    const auto target_backup = backups_root / (tid_str.toStdString() + "_auto_" + stamp.toStdString());
    std::filesystem::copy(found_save_dir, target_backup,
                          std::filesystem::copy_options::recursive | std::filesystem::copy_options::overwrite_existing,
                          ec);

    // Keep at most 5 recent auto-backups per game
    std::vector<std::filesystem::path> existing_backups;
    for (const auto& b_entry : std::filesystem::directory_iterator(backups_root, ec)) {
        if (b_entry.is_directory()) {
            existing_backups.push_back(b_entry.path());
        }
    }
    std::sort(existing_backups.begin(), existing_backups.end());
    while (existing_backups.size() > 5) {
        std::filesystem::remove_all(existing_backups.front(), ec);
        existing_backups.erase(existing_backups.begin());
    }
}

void StormSaveSyncDialog::OnTimeMachineClicked() {
    QString selected_tid;
    if (m_saves_table && m_saves_table->currentRow() >= 0) {
        if (auto* item = m_saves_table->item(m_saves_table->currentRow(), 1)) {
            selected_tid = item->text().trimmed().toUpper();
        }
    }
    if (selected_tid.isEmpty() && m_target_program_id != 0) {
        selected_tid = QStringLiteral("%1").arg(m_target_program_id, 16, 16, QLatin1Char('0')).toUpper();
    }

    const auto pal = StormTheme::GetThemePalette();
    QDialog dlg(this);
    dlg.setWindowTitle(tr("Тайм-машина сохранений - Локальные снимки и бэкапы"));
    dlg.resize(760, 480);
    dlg.setMinimumSize(720, 420);
    dlg.setStyleSheet(styleSheet());

    auto* vbox = new QVBoxLayout(&dlg);
    vbox->setContentsMargins(14, 14, 14, 14);
    vbox->setSpacing(10);

    auto* info_lbl = new QLabel(
        tr("Автоматические снимки сохранений создаются при каждом запуске и выходе из игры (хранится до 5 последних копий на игру). Вы также можете создать снимок вручную или откатить сохранение к любой точке."),
        &dlg);
    info_lbl->setWordWrap(true);
    info_lbl->setStyleSheet(QStringLiteral("color: %1; font-size: 12px;").arg(pal.textPrimary));
    vbox->addWidget(info_lbl);

    auto* table = new QTableWidget(&dlg);
    table->setColumnCount(4);
    table->setHorizontalHeaderLabels({tr("Игра"), tr("Title ID"), tr("Дата снимка"), tr("Путь к бэкапу")});
    table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->verticalHeader()->setVisible(false);
    vbox->addWidget(table, 1);

    auto populate_backups = [&]() {
        table->setRowCount(0);
        const auto nand_dir = Common::FS::GetEdenPath(Common::FS::EdenPath::NANDDir);
        const auto backups_root = nand_dir / "user" / "save_backups";
        std::error_code ec;
        if (std::filesystem::exists(backups_root, ec)) {
            for (const auto& tid_dir : std::filesystem::directory_iterator(backups_root, ec)) {
                if (!tid_dir.is_directory()) continue;
                const QString tid = QString::fromStdString(tid_dir.path().filename().string()).toUpper();
                if (!selected_tid.isEmpty() && tid != selected_tid) continue;
                const QString gname = ResolveGameTitle(tid);
                for (const auto& snap : std::filesystem::directory_iterator(tid_dir.path(), ec)) {
                    if (!snap.is_directory()) continue;
                    const int r = table->rowCount();
                    table->insertRow(r);
                    table->setItem(r, 0, new QTableWidgetItem(gname));
                    table->setItem(r, 1, new QTableWidgetItem(tid));
                    const QFileInfo fi(QString::fromStdString(Common::FS::PathToUTF8String(snap.path())));
                    table->setItem(r, 2, new QTableWidgetItem(fi.lastModified().toString(QStringLiteral("dd.MM.yyyy HH:mm:ss"))));
                    table->setItem(r, 3, new QTableWidgetItem(fi.absoluteFilePath()));
                }
            }
        }
    };
    populate_backups();

    auto* btn_row = new QHBoxLayout();
    auto* btn_create_now = new QPushButton(tr("Создать снимок выбранной игры"), &dlg);
    btn_create_now->setIcon(MakeDialogVectorIcon(DialogIcon::Plus, QColor(pal.accent), 16));
    btn_create_now->setMinimumHeight(30);
    connect(btn_create_now, &QPushButton::clicked, &dlg, [&]() {
        if (selected_tid.isEmpty() && !m_items.isEmpty()) {
            selected_tid = m_items.firstKey();
        }
        if (selected_tid.isEmpty()) {
            QMessageBox::information(&dlg, tr("Тайм-машина"), tr("Выберите игру в таблице сохранений для создания снимка."));
            return;
        }
        bool ok = false;
        const u64 tid_val = selected_tid.toULongLong(&ok, 16);
        if (ok && tid_val != 0) {
            CreateAutoBackupForTitle(tid_val);
            populate_backups();
        }
    });
    btn_row->addWidget(btn_create_now);

    auto* btn_restore = new QPushButton(tr("Восстановить выбранный снимок"), &dlg);
    const QString rst_fg = StormTheme::ContrastTextForHex(pal.accent);
    btn_restore->setIcon(MakeDialogVectorIcon(DialogIcon::Restore, QColor(rst_fg), 16));
    btn_restore->setMinimumHeight(30);
    StormDesign::ApplyDynamicProperty(btn_restore, "stormVariant", QStringLiteral("primary"));
    connect(btn_restore, &QPushButton::clicked, &dlg, [&]() {
        const int r = table->currentRow();
        if (r < 0) return;
        const QString tid = table->item(r, 1)->text();
        const QString snap_path = table->item(r, 3)->text();
        if (QMessageBox::question(&dlg, tr("Восстановление сохранения"),
                                  tr("Заменить текущее сохранение игры %1 снимком от %2?")
                                      .arg(table->item(r, 0)->text(), table->item(r, 2)->text()),
                                  QMessageBox::Yes | QMessageBox::No) != QMessageBox::Yes) {
            return;
        }
        const auto dst_dir = GetLocalSaveDirForTitle(tid);
        std::error_code ec;
        std::filesystem::remove_all(dst_dir, ec);
        std::filesystem::create_directories(dst_dir, ec);
        std::filesystem::copy(std::filesystem::path(Common::FS::ToU8String(snap_path.toStdString())),
                              dst_dir,
                              std::filesystem::copy_options::recursive | std::filesystem::copy_options::overwrite_existing,
                              ec);
        ScanLocalSaves();
        PopulateTable();
        QMessageBox::information(&dlg, tr("Тайм-машина"), tr("Сохранение успешно восстановлено из снимка."));
    });
    btn_row->addWidget(btn_restore);

    btn_row->addStretch(1);
    auto* btn_close = new QPushButton(tr("Закрыть"), &dlg);
    connect(btn_close, &QPushButton::clicked, &dlg, &QDialog::accept);
    btn_row->addWidget(btn_close);
    vbox->addLayout(btn_row);

    dlg.exec();
}

