// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#ifdef _WIN32
#include <windows.h>
#endif
#include "storm_switch/storm_games_world_dialog.h"
#include "storm_switch/common/storm_network_manager.h"
#include "storm_switch/common/storm_design_engine.h"
#include <atomic>
#include <mutex>
#include <thread>
#include <tuple>
#include <unordered_map>

#include "storm_switch/storm_catalog_cache.h"
#include "storm_switch/storm_sgw_catalog_utils.h"
#include "common/fs/fs.h"
#include "common/fs/path_util.h"
#include "common/logging.h"
#include "common/polyfill_thread.h"
#include "common/scm_rev.h"
#include "common/scope_exit.h"
#include "storm_switch/common/storm_lang.h"
#include "storm_switch/common/storm_theme.h"
#include "storm_switch/common/storm_webp_decoder.h"
#include <QtConcurrent/QtConcurrentRun>
#include <QImageReader>

#include <algorithm>
#include <QClipboard>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QDirIterator>
#include <QEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QGroupBox>
#include <QGuiApplication>
#include <QMouseEvent>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPointer>
#include <QPainter>
#include <QPainterPath>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QScreen>
#include <QSettings>
#include <QShowEvent>
#include <QSplitter>
#include <QSslConfiguration>
#include <QSslSocket>
#include <QTimer>
#include <QStandardPaths>
#include <QTextBrowser>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>
#include <QComboBox>
#include <QGridLayout>

#include "qt_common/titledb.h"
#include "qt_common/config/uisettings.h"
#include "qt_common/qt_common.h"
#include "storm_switch/configuration/storm_ui_structure_helper.h"


namespace StormGamesWorldInternal {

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
    Package,
};

struct KnownCloudVariant {
    QString ext;
    QString size;
    qint64 file_size_bytes{0};
};

using LocalPackageVersionInfo = StormGamesWorldDialog::LocalPackageVersionInfo;

QIcon MakeDialogVectorIcon(DialogIcon kind, const QColor& color, int size = 16);
QString SanitizeFileName(QString name);
QString SanitizeLibretroName(QString name);
QString GetVerifiedCoverUrlForTid(const QString& tid);
QString LocalizeSizeString(QString size_str);
const QMap<QString, QVector<KnownCloudVariant>>& GetKnownCloudVariants();
int ExtractModCount(const QString& title, const QString& final_title, const QStringList& texts);
int ExtractModCountFast(const QString& str);
int ExtractDlcCountFast(const QString& str);
bool IsAuxiliarySubfolder(const QString& path_str);
QString NormalizeSha256Hex(QString value);
QString ExtractSha256FromJson(const QJsonObject& obj);
QString ExtractSha256FromReplyHeaders(const QNetworkReply* reply);
QString ComputeFileSha256Hex(const QString& file_path);
void ExecStormWorldDlcListDialog(QWidget* parent, const StormWorldGame& game);

extern std::mutex s_global_cache_mutex;
extern std::vector<StormGamesWorldDialog::DownloadedFileInfo> s_global_cached_dir_files;
extern std::map<u64, std::set<QString>> s_global_installed_title_id_formats;
extern std::map<QString, std::set<QString>> s_global_installed_title_formats;
extern std::unordered_map<std::string, LocalPackageVersionInfo> s_global_pkg_ver_cache;
extern bool s_global_cache_ready;
extern std::atomic<u64> s_global_cache_version;
extern QJsonArray s_cached_catalog_games;
extern QByteArray s_cached_catalog_hash;
extern QByteArray s_cached_catalog_etag;
extern qint64 s_last_catalog_fetch_ms;
extern std::atomic<qint64> s_last_scanner_finish_ms;
extern std::atomic<bool> s_scan_in_progress;
extern StormGamesWorldDialog* s_active_dialog;
extern std::atomic<bool> s_scanner_shutting_down;
extern std::mutex s_scanner_thread_mutex;
extern std::jthread s_scanner_thread;

void LoadDownloadedIndexDiskCache();
void SaveDownloadedIndexDiskCache();

} // namespace StormGamesWorldInternal

using namespace StormGamesWorldInternal;
