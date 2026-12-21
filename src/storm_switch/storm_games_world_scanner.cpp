// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "storm_switch/storm_games_world_internal.h"

namespace StormGamesWorldInternal {

std::mutex s_global_cache_mutex;
std::vector<StormGamesWorldDialog::DownloadedFileInfo> s_global_cached_dir_files;
std::map<u64, std::set<QString>> s_global_installed_title_id_formats;
std::map<QString, std::set<QString>> s_global_installed_title_formats;
std::unordered_map<std::string, LocalPackageVersionInfo> s_global_pkg_ver_cache;
bool s_global_cache_ready = false;
std::atomic<u64> s_global_cache_version{0};
QJsonArray s_cached_catalog_games;
QByteArray s_cached_catalog_hash;
QByteArray s_cached_catalog_etag;
qint64 s_last_catalog_fetch_ms = 0;
std::atomic<qint64> s_last_scanner_finish_ms{0};
std::atomic<bool> s_scan_in_progress{false};
StormGamesWorldDialog* s_active_dialog{nullptr};
std::atomic<bool> s_scanner_shutting_down{false};
std::mutex s_scanner_thread_mutex;
std::jthread s_scanner_thread;

static LocalPackageVersionInfo ExtractLocalPackageVersionInfo(
    const QFileInfo& fi,
    const QMap<QString, QJsonObject>& meta_by_path,
    const QMap<QString, QJsonObject>& meta_by_name) {

    LocalPackageVersionInfo pkg;
    const QString lower_file = fi.fileName().toLower();
    pkg.path = fi.absoluteFilePath();
    pkg.size = fi.size();
    pkg.mtime = fi.lastModified().toMSecsSinceEpoch();
    pkg.mod_count = ExtractModCountFast(lower_file);
    pkg.dlc_count = ExtractDlcCountFast(lower_file);
    pkg.has_rus = lower_file.contains(QStringLiteral("rus")) || lower_file.contains(QStringLiteral("рус"));

    const QString clean_path = QDir::cleanPath(fi.absoluteFilePath()).toLower();
    QJsonObject meta_obj;
    if (meta_by_path.contains(clean_path)) {
        meta_obj = meta_by_path.value(clean_path);
    } else if (meta_by_name.contains(lower_file)) {
        meta_obj = meta_by_name.value(lower_file);
    }

    if (!meta_obj.isEmpty()) {
        pkg.tid = meta_obj[QStringLiteral("id")].toString().trimmed().toUpper();
        pkg.title = meta_obj[QStringLiteral("name")].toString().trimmed();
        pkg.display_ver = meta_obj[QStringLiteral("version")].toString().trimmed();
        pkg.internal_ver = meta_obj[QStringLiteral("internal_version")].toString().trimmed();
    }

    static const QRegularExpression tid_rx(QStringLiteral(R"(\b(01[0-9A-Fa-f]{14})\b)"));
    static const QRegularExpression tid_bracket_rx(QStringLiteral(R"(\[([0-9A-Fa-f]{16})\])"));
    static const QRegularExpression ver_rx(QStringLiteral(R"(\(\s*([^-\)]+?)\s*-\s*(\d+)\s*-\s*([0-9A-Fa-f]{16})\s*\))"));

    if (pkg.tid.isEmpty()) {
        auto m_v = ver_rx.match(fi.fileName());
        if (m_v.hasMatch()) {
            pkg.display_ver = m_v.captured(1).trimmed();
            pkg.internal_ver = m_v.captured(2).trimmed();
            pkg.tid = m_v.captured(3).toUpper();
        } else {
            auto m_b = tid_bracket_rx.match(fi.fileName());
            if (m_b.hasMatch()) {
                pkg.tid = m_b.captured(1).toUpper();
            } else {
                auto m_tid = tid_rx.match(fi.fileName());
                if (m_tid.hasMatch()) {
                    pkg.tid = m_tid.captured(1).toUpper();
                }
            }
        }
    }

    if (pkg.title.isEmpty()) {
        bool ok_tid = false;
        const u64 tid_val = pkg.tid.toULongLong(&ok_tid, 16);
        if (ok_tid && tid_val != 0 && TitleDB::TitleDatabase::Instance().IsLoaded()) {
            auto entry = TitleDB::TitleDatabase::Instance().Lookup(tid_val);
            if (!entry || entry->name.empty()) {
                entry = TitleDB::TitleDatabase::Instance().Lookup(tid_val & ~0x1FFFULL);
            }
            if (entry && !entry->name.empty()) {
                pkg.title = QString::fromStdString(entry->name);
            }
        }
        if (pkg.title.isEmpty()) {
            QString clean = fi.completeBaseName();
            static const QRegularExpression strip_rx(QStringLiteral(R"(\s*(\[[^\]]*\]|\([^\)]*\)).*$)"));
            clean = clean.remove(strip_rx).trimmed();
            pkg.title = clean.isEmpty() ? fi.completeBaseName() : clean;
        }
    }

    if (pkg.display_ver.isEmpty()) {
        static const QRegularExpression fn_ver_regex(QStringLiteral(R"((?:[\(\[\s]v?|\b)([0-9]+\.[0-9]+(?:\.[0-9]+)*)(?!\s*(?:GB|MB|KB|TB|ГБ|МБ|КБ|Б|B)\b))"));
        auto m_ver = fn_ver_regex.match(fi.fileName());
        if (m_ver.hasMatch()) {
            pkg.display_ver = m_ver.captured(1).trimmed();
        } else {
            pkg.display_ver = QStringLiteral("1.0.0");
        }
    }

    while (pkg.display_ver.startsWith(QLatin1Char('v'), Qt::CaseInsensitive)) {
        pkg.display_ver.remove(0, 1);
    }
    pkg.display_ver = pkg.display_ver.trimmed();

    return pkg;
}

void LoadDownloadedIndexDiskCache() {
    const auto index_path = Common::FS::GetEdenPath(Common::FS::EdenPath::CacheDir) / "sgw_downloaded_index_v2.json";
    const QString qindex_path = QString::fromStdString(Common::FS::PathToUTF8String(index_path));
    QFile file(qindex_path);
    if (!file.open(QFile::ReadOnly)) {
        return;
    }
    const auto doc = QJsonDocument::fromJson(file.readAll());
    if (!doc.isArray()) {
        return;
    }
    const auto arr = doc.array();
    s_global_cached_dir_files.clear();
    s_global_pkg_ver_cache.clear();
    s_global_installed_title_id_formats.clear();
    s_global_installed_title_formats.clear();

    for (const auto& val : arr) {
        if (!val.isObject()) continue;
        const auto obj = val.toObject();

        LocalPackageVersionInfo pkg;
        pkg.path = obj[QStringLiteral("path")].toString();
        pkg.size = obj[QStringLiteral("size")].toVariant().toLongLong();
        pkg.mtime = obj[QStringLiteral("mtime")].toVariant().toLongLong();
        pkg.tid = obj[QStringLiteral("tid")].toString();
        pkg.title = obj[QStringLiteral("title")].toString();
        pkg.display_ver = obj[QStringLiteral("display_ver")].toString();
        pkg.internal_ver = obj[QStringLiteral("internal_ver")].toString();
        pkg.has_rus = obj[QStringLiteral("has_rus")].toBool();
        pkg.mod_count = obj[QStringLiteral("mod_count")].toInt();
        pkg.dlc_count = obj[QStringLiteral("dlc_count")].toInt();

        const std::string cache_key = pkg.path.toStdString() + "|" +
                                      std::to_string(pkg.size) + "|" +
                                      std::to_string(pkg.mtime);
        s_global_pkg_ver_cache[cache_key] = pkg;

        QFileInfo fi(pkg.path);
        const QString lower_file = fi.fileName().toLower();

        StormGamesWorldDialog::DownloadedFileInfo info;
        info.file_path = pkg.path;
        info.file_name = fi.fileName();
        info.extension = fi.suffix().toLower();
        info.complete_base_name = fi.completeBaseName().toLower();
        info.lower_name = lower_file;
        info.size = pkg.size;
        info.tid = pkg.tid;
        info.title = pkg.title;
        info.version = pkg.display_ver;
        info.internal_version = pkg.internal_ver;
        info.has_rus = pkg.has_rus;
        info.mod_count = pkg.mod_count;
        info.dlc_count = pkg.dlc_count;
        info.has_mod = (pkg.mod_count > 0);
        info.has_dlc = (pkg.dlc_count > 0);

        const QString ext = info.extension.trimmed().toLower();
        bool ok_fid = false;
        const u64 fid_val = info.tid.toULongLong(&ok_fid, 16);
        if (ok_fid && fid_val != 0) {
            s_global_installed_title_id_formats[fid_val].insert(ext);
            s_global_installed_title_id_formats[fid_val & ~0x1FFFULL].insert(ext);
        }
        const QString n_title = SanitizeFileName(info.title).trimmed().toLower();
        if (!n_title.isEmpty()) {
            s_global_installed_title_formats[n_title].insert(ext);
        }
        const QString n_base = fi.completeBaseName().trimmed().toLower();
        if (!n_base.isEmpty()) {
            s_global_installed_title_formats[n_base].insert(ext);
        }

        s_global_cached_dir_files.push_back(std::move(info));
    }
    s_global_cache_ready = true;
    s_global_cache_version.fetch_add(1, std::memory_order_release);
}

void SaveDownloadedIndexDiskCache() {
    const auto index_path = Common::FS::GetEdenPath(Common::FS::EdenPath::CacheDir) / "sgw_downloaded_index_v2.json";
    const QString qindex_path = QString::fromStdString(Common::FS::PathToUTF8String(index_path));
    const QString tmp_path = qindex_path + QStringLiteral(".tmp");

    QJsonArray arr;
    {
        std::lock_guard<std::mutex> lock(s_global_cache_mutex);
        for (const auto& [key, pkg] : s_global_pkg_ver_cache) {
            QJsonObject obj;
            obj[QStringLiteral("path")] = pkg.path;
            obj[QStringLiteral("size")] = pkg.size;
            obj[QStringLiteral("mtime")] = pkg.mtime;
            obj[QStringLiteral("tid")] = pkg.tid;
            obj[QStringLiteral("title")] = pkg.title;
            obj[QStringLiteral("display_ver")] = pkg.display_ver;
            obj[QStringLiteral("internal_ver")] = pkg.internal_ver;
            obj[QStringLiteral("has_rus")] = pkg.has_rus;
            obj[QStringLiteral("mod_count")] = pkg.mod_count;
            obj[QStringLiteral("dlc_count")] = pkg.dlc_count;
            arr.append(obj);
        }
    }

    QFile file(tmp_path);
    if (file.open(QFile::WriteOnly)) {
        file.write(QJsonDocument(arr).toJson(QJsonDocument::Compact));
        file.close();
        QFile::remove(qindex_path);
        file.rename(qindex_path);
    }
}

} // namespace StormGamesWorldInternal

void StormGamesWorldDialog::StopBackgroundScanner() {
    s_scanner_shutting_down.store(true, std::memory_order_release);
    std::jthread worker;
    {
        std::lock_guard<std::mutex> lock(s_scanner_thread_mutex);
        worker = std::move(s_scanner_thread);
    }
    if (worker.joinable()) {
        worker.request_stop();
        worker.join();
    }
}

void StormGamesWorldDialog::StartBackgroundScanner() {
    if (s_scanner_shutting_down.load(std::memory_order_acquire)) {
        return;
    }
    const qint64 now_ms = QDateTime::currentMSecsSinceEpoch();
    const qint64 last_finish = s_last_scanner_finish_ms.load(std::memory_order_acquire);
    if (last_finish > 0 && (now_ms - last_finish) < 60LL * 1000LL) {
        return; // Cooldown: avoid re-scanning disk on rapid reopen
    }
    if (s_scan_in_progress.exchange(true)) {
        return; // Scan already in progress
    }

    // M-11: Snapshot user-configured game_dirs on calling thread with zero disk probes.
    QStringList dirs_to_scan;
    for (const auto& gd : UISettings::values.game_dirs) {
        const QString gpath = QString::fromStdString(gd.path).trimmed();
        if (gpath.isEmpty()) continue;
        if (gpath == QStringLiteral("SDMC") || gpath == QStringLiteral("UserNAND") ||
            gpath == QStringLiteral("SysNAND")) {
            continue;
        }
        const QString clean = QDir::cleanPath(gpath);
        if (!dirs_to_scan.contains(clean)) {
            dirs_to_scan.append(clean);
        }
    }
    if (dirs_to_scan.isEmpty()) {
        s_scan_in_progress = false;
        return;
    }

    std::jthread prev_worker;
    {
        std::lock_guard<std::mutex> lock(s_scanner_thread_mutex);
        if (s_scanner_shutting_down.load(std::memory_order_acquire)) {
            s_scan_in_progress = false;
            return;
        }
        prev_worker = std::move(s_scanner_thread);
        // A-13: managed jthread with stop_token instead of detached std::thread.
        s_scanner_thread = std::jthread([dirs_to_scan = std::move(dirs_to_scan)](std::stop_token stoken) {
            SCOPE_EXIT {
                s_scan_in_progress = false;
            };
            const auto is_stopped = [&stoken]() {
                return stoken.stop_requested() ||
                       s_scanner_shutting_down.load(std::memory_order_acquire);
            };
#ifdef _WIN32
            SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
#endif
            if (is_stopped()) {
                return;
            }
            {
                std::lock_guard<std::mutex> lock(s_global_cache_mutex);
                if (!s_global_cache_ready) {
                    LoadDownloadedIndexDiskCache();
                }
            }
            if (is_stopped()) {
                return;
            }

            // Load file_metadata_cache.json if available
            QMap<QString, QJsonObject> meta_by_name;
            QMap<QString, QJsonObject> meta_by_path;
            const auto meta_cache_path = Common::FS::PathToUTF8String(
                Common::FS::GetEdenPath(Common::FS::EdenPath::CacheDir) / "game_list" / "file_metadata_cache.json");
            QFile meta_file(QString::fromStdString(meta_cache_path));
            if (meta_file.open(QFile::ReadOnly)) {
                const auto doc = QJsonDocument::fromJson(meta_file.readAll());
                if (doc.isObject()) {
                    const auto root = doc.object();
                    for (auto it = root.begin(); it != root.end(); ++it) {
                        const auto obj = it.value().toObject();
                        const QString key = it.key();
                        meta_by_path.insert(QDir::cleanPath(key).toLower(), obj);
                        const QString base_fn = QFileInfo(key).fileName().toLower();
                        meta_by_name.insert(base_fn, obj);
                    }
                }
            }

            static const QStringList filters{
                QStringLiteral("*.nsp"), QStringLiteral("*.xci"), QStringLiteral("*.nsz"),
                QStringLiteral("*.xcz"), QStringLiteral("*.nca"), QStringLiteral("*.nro")
            };

            std::vector<StormGamesWorldDialog::DownloadedFileInfo> new_files;
            std::map<u64, std::set<QString>> new_installed_title_id_formats;
            std::map<QString, std::set<QString>> new_installed_title_formats;
            QSet<QString> seen_paths;

            for (const auto& scan_dir : dirs_to_scan) {
                if (is_stopped()) {
                    return;
                }
                if (!QDir(scan_dir).exists()) {
                    continue;
                }
                QDirIterator it(scan_dir, filters, QDir::Files, QDirIterator::Subdirectories);
                while (it.hasNext()) {
                    if (is_stopped()) {
                        return;
                    }
                    it.next();
                    const QFileInfo fi = it.fileInfo();
                    const QString rel = QDir(scan_dir).relativeFilePath(fi.absoluteFilePath());
                    if (rel.toLower().contains(QStringLiteral("rutracker_downloads")) ||
                        fi.absoluteFilePath().toLower().contains(QStringLiteral("rutracker_downloads"))) {
                        continue;
                    }
                    if (rel.count(QLatin1Char('/')) > 2 || rel.count(QLatin1Char('\\')) > 2) {
                        continue;
                    }
                    const QString lower_file = fi.fileName().toLower();
                    const bool is_nro = lower_file.endsWith(QStringLiteral(".nro"));
                    const qint64 min_size = is_nro ? (32 * 1024) : (1024 * 1024);
                    if (fi.size() < min_size) continue;

                    const QString clean_path = QDir::cleanPath(fi.absoluteFilePath()).toLower();
                    if (seen_paths.contains(clean_path)) continue;
                    seen_paths.insert(clean_path);

                    const qint64 mtime = fi.lastModified().toMSecsSinceEpoch();
                    const std::string cache_key = fi.absoluteFilePath().toStdString() + "|" +
                                                  std::to_string(fi.size()) + "|" +
                                                  std::to_string(mtime);

                    LocalPackageVersionInfo pkg_info;
                    bool found_in_cache = false;
                    {
                        std::lock_guard<std::mutex> lock(s_global_cache_mutex);
                        auto it_c = s_global_pkg_ver_cache.find(cache_key);
                        if (it_c != s_global_pkg_ver_cache.end()) {
                            pkg_info = it_c->second;
                            found_in_cache = true;
                        }
                    }

                    if (!found_in_cache) {
                        pkg_info = ExtractLocalPackageVersionInfo(fi, meta_by_path, meta_by_name);
                        pkg_info.path = fi.absoluteFilePath();
                        pkg_info.size = fi.size();
                        pkg_info.mtime = mtime;
                        std::lock_guard<std::mutex> lock(s_global_cache_mutex);
                        s_global_pkg_ver_cache[cache_key] = pkg_info;
                    }

                    StormGamesWorldDialog::DownloadedFileInfo info;
                    info.file_path = fi.absoluteFilePath();
                    info.file_name = fi.fileName();
                    info.extension = fi.suffix().toLower();
                    info.complete_base_name = fi.completeBaseName().toLower();
                    info.lower_name = lower_file;
                    info.size = fi.size();
                    info.tid = pkg_info.tid;
                    info.title = pkg_info.title;
                    info.version = pkg_info.display_ver;
                    info.internal_version = pkg_info.internal_ver;
                    info.has_rus = pkg_info.has_rus;
                    info.mod_count = pkg_info.mod_count;
                    info.dlc_count = pkg_info.dlc_count;
                    info.has_mod = (info.mod_count > 0);
                    info.has_dlc = (info.dlc_count > 0);

                    const QString ext = info.extension.trimmed().toLower();
                    bool ok_fid = false;
                    const u64 fid_val = info.tid.toULongLong(&ok_fid, 16);
                    if (ok_fid && fid_val != 0) {
                        new_installed_title_id_formats[fid_val].insert(ext);
                        new_installed_title_id_formats[fid_val & ~0x1FFFULL].insert(ext);
                    }
                    const QString n_title = SanitizeFileName(info.title).trimmed().toLower();
                    if (!n_title.isEmpty()) {
                        new_installed_title_formats[n_title].insert(ext);
                    }
                    const QString n_base = fi.completeBaseName().trimmed().toLower();
                    if (!n_base.isEmpty()) {
                        new_installed_title_formats[n_base].insert(ext);
                    }

                    new_files.push_back(std::move(info));
                }
            }

            if (is_stopped()) {
                return;
            }

            bool changed = false;
            {
                std::lock_guard<std::mutex> lock(s_global_cache_mutex);
                if (s_global_cached_dir_files.size() != new_files.size()) {
                    changed = true;
                } else {
                    for (size_t i = 0; i < new_files.size(); ++i) {
                        if (new_files[i].file_path != s_global_cached_dir_files[i].file_path ||
                            new_files[i].size != s_global_cached_dir_files[i].size) {
                            changed = true;
                            break;
                        }
                    }
                }
                s_global_cached_dir_files = std::move(new_files);
                s_global_installed_title_id_formats = std::move(new_installed_title_id_formats);
                s_global_installed_title_formats = std::move(new_installed_title_formats);
                s_global_cache_ready = true;
                s_global_cache_version.fetch_add(1, std::memory_order_release);
            }
            s_last_scanner_finish_ms.store(QDateTime::currentMSecsSinceEpoch(), std::memory_order_release);

            if (is_stopped()) {
                return;
            }

            SaveDownloadedIndexDiskCache();

            if (changed && !is_stopped()) {
                std::lock_guard<std::mutex> lock(s_global_cache_mutex);
                if (s_active_dialog && !is_stopped()) {
                    QPointer<StormGamesWorldDialog> safe_dlg(s_active_dialog);
                    QMetaObject::invokeMethod(safe_dlg.data(), [safe_dlg]() {
                        if (safe_dlg) {
                            safe_dlg->RefreshDownloadedFilesCache(safe_dlg->GetDefaultDownloadDir());
                            safe_dlg->PopulateGameList();
                        }
                    }, Qt::QueuedConnection);
                }
            }
        });
    }
    if (prev_worker.joinable()) {
        prev_worker.join();
    }
}


QString StormGamesWorldDialog::GetDefaultDownloadDir() const {
    QSettings settings;
    QString dir = settings.value(QStringLiteral("StormGamesWorld/download_dir")).toString().trimmed();
    if (!dir.isEmpty() && IsAuxiliarySubfolder(dir)) {
        QDir parent_dir(dir);
        if (parent_dir.cdUp() && !IsAuxiliarySubfolder(parent_dir.absolutePath()) && parent_dir.exists()) {
            dir = parent_dir.absolutePath();
            settings.setValue(QStringLiteral("StormGamesWorld/download_dir"), dir);
        } else {
            dir.clear();
        }
    }
    if (dir.isEmpty() or !QDir(dir).exists()) {
        for (const auto bitand gd : UISettings::values.game_dirs) {
            const QString p = QString::fromStdString(gd.path).trimmed();
            if (!p.isEmpty() and !IsAuxiliarySubfolder(p) and QDir(p).exists()) {
                dir = p;
                break;
            }
        }
    }
    if (dir.isEmpty() or !QDir(dir).exists()) {
        dir = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation) + QStringLiteral("/STORM_SWITCH_GAMES");
        QDir().mkpath(dir);
    }
    return dir;
}

void StormGamesWorldDialog::SaveDownloadDir(const QString bitand dir) {
    QSettings settings;
    settings.setValue(QStringLiteral("StormGamesWorld/download_dir"), dir);
}

void StormGamesWorldDialog::RefreshDownloadedFilesCache(const QString bitand dir_path) const {
    // 0 ms O(1) Fast Path: version match skips mutex & deep copy completely
    const u64 cur_ver = s_global_cache_version.load(std::memory_order_acquire);
    if (cur_ver != 0 && cached_dir_version_ == cur_ver && cached_dir_path == dir_path) {
        return;
    }
    {
        std::lock_guard<std::mutex> lock(s_global_cache_mutex);
        if (!s_global_cache_ready) {
            LoadDownloadedIndexDiskCache();
        }
        if (s_global_cache_ready && !s_global_cached_dir_files.empty()) {
            cached_dir_files = s_global_cached_dir_files;
            installed_title_id_formats_ = s_global_installed_title_id_formats;
            installed_title_formats_ = s_global_installed_title_formats;
            cached_dir_path = dir_path;
            cached_dir_version_ = s_global_cache_version.load(std::memory_order_acquire);
            return;
        }
    }
    // Collect all unique directories to scan: download dir + real UISettings::values.game_dirs
    QStringList dirs_to_scan;
    QString key_builder = dir_path.trimmed();

    if (!dir_path.isEmpty() and QDir(dir_path).exists()) {
        dirs_to_scan.append(QDir::cleanPath(dir_path));
    }

    for (const auto bitand gd : UISettings::values.game_dirs) {
        const QString gpath = QString::fromStdString(gd.path).trimmed();
        if (gpath.isEmpty()) continue;
        if (gpath == QStringLiteral("SDMC") or gpath == QStringLiteral("UserNAND") or
            gpath == QStringLiteral("SysNAND")) {
            continue;
        }
        if (!QDir(gpath).exists()) continue;
        const QString clean = QDir::cleanPath(gpath);
        if (!dirs_to_scan.contains(clean)) {
            dirs_to_scan.append(clean);
        }
        key_builder += QLatin1Char(';') + clean;
    }

    if (dirs_to_scan.isEmpty()) {
        cached_dir_files.clear();
        installed_title_id_formats_.clear();
        installed_title_formats_.clear();
        cached_dir_path = key_builder;
        return;
    }

    if (cached_dir_path == key_builder and !cached_dir_files.empty()) {
        return;
    }

    cached_dir_files.clear();
    installed_title_id_formats_.clear();
    installed_title_formats_.clear();
    cached_dir_path = key_builder;

    // Load file_metadata_cache.json if available
    QMap<QString, QJsonObject> meta_by_name;
    QMap<QString, QJsonObject> meta_by_path;
    const auto meta_cache_path = Common::FS::PathToUTF8String(
        Common::FS::GetEdenPath(Common::FS::EdenPath::CacheDir) / "game_list" / "file_metadata_cache.json");
    QFile meta_file(QString::fromStdString(meta_cache_path));
    if (meta_file.open(QFile::ReadOnly)) {
        const auto doc = QJsonDocument::fromJson(meta_file.readAll());
        if (doc.isObject()) {
            const auto root = doc.object();
            for (auto it = root.begin(); it != root.end(); ++it) {
                const auto obj = it.value().toObject();
                const QString key = it.key();
                meta_by_path.insert(QDir::cleanPath(key).toLower(), obj);
                const QString base_fn = QFileInfo(key).fileName().toLower();
                meta_by_name.insert(base_fn, obj);
            }
        }
    }

    static const QRegularExpression tid_rx(QStringLiteral(R"(\b(01[0-9A-Fa-f]{14})\b)"));
    static const QRegularExpression tid_bracket_rx(QStringLiteral(R"(\[([0-9A-Fa-f]{16})\])"));
    static const QRegularExpression ver_rx(QStringLiteral(R"(\(\s*([^-\)]+?)\s*-\s*(\d+)\s*-\s*([0-9A-Fa-f]{16})\s*\))"));
    static const QStringList filters{
        QStringLiteral("*.nsp"), QStringLiteral("*.xci"), QStringLiteral("*.nsz"),
        QStringLiteral("*.xcz"), QStringLiteral("*.nca"), QStringLiteral("*.nro")
    };

    QSet<QString> seen_paths;

    for (const auto bitand scan_dir : dirs_to_scan) {
        QDirIterator it(scan_dir, filters, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            it.next();
            const QFileInfo fi = it.fileInfo();

            // Strictly ignore RuTracker_Downloads and limit depth to 2 levels of subdirectories
            const QString rel = QDir(scan_dir).relativeFilePath(fi.absoluteFilePath());
            if (rel.toLower().contains(QStringLiteral("rutracker_downloads")) ||
                fi.absoluteFilePath().toLower().contains(QStringLiteral("rutracker_downloads"))) {
                continue;
            }
            if (rel.count(QLatin1Char('/')) > 2 or rel.count(QLatin1Char('\\')) > 2) {
                continue;
            }

            const QString lower_file = fi.fileName().toLower();
            const bool is_nro = lower_file.endsWith(QStringLiteral(".nro"));
            const qint64 min_size = is_nro ? (32 * 1024) : (1024 * 1024);
            if (fi.size() < min_size) continue;

            const QString clean_path = QDir::cleanPath(fi.absoluteFilePath()).toLower();
            if (seen_paths.contains(clean_path)) continue;
            seen_paths.insert(clean_path);

            DownloadedFileInfo info;
            info.file_path = fi.absoluteFilePath();
            info.file_name = fi.fileName();
            info.extension = fi.suffix().toLower();
            info.complete_base_name = fi.completeBaseName().toLower();
            info.lower_name = lower_file;
            info.size = fi.size();
            info.mod_count = ExtractModCountFast(lower_file);
            info.dlc_count = ExtractDlcCountFast(lower_file);
            info.has_rus = lower_file.contains(QStringLiteral("rus")) or lower_file.contains(QStringLiteral("рус"));
            info.has_mod = (info.mod_count > 0);
            info.has_dlc = (info.dlc_count > 0);

            // Try to obtain metadata from cache
            QJsonObject meta_obj;
            if (meta_by_path.contains(clean_path)) {
                meta_obj = meta_by_path.value(clean_path);
            } else if (meta_by_name.contains(lower_file)) {
                meta_obj = meta_by_name.value(lower_file);
            }

            if (!meta_obj.isEmpty()) {
                info.tid = meta_obj[QStringLiteral("id")].toString().trimmed().toUpper();
                info.title = meta_obj[QStringLiteral("name")].toString().trimmed();
                info.version = meta_obj[QStringLiteral("version")].toString().trimmed();
                info.internal_version = meta_obj[QStringLiteral("internal_version")].toString().trimmed();
            }

            // Fallbacks if not in metadata cache
            if (info.tid.isEmpty()) {
                auto m_v = ver_rx.match(fi.fileName());
                if (m_v.hasMatch()) {
                    info.version = m_v.captured(1).trimmed();
                    info.tid = m_v.captured(3).toUpper();
                } else {
                    auto m_b = tid_bracket_rx.match(fi.fileName());
                    if (m_b.hasMatch()) {
                        info.tid = m_b.captured(1).toUpper();
                    } else {
                        auto m_tid = tid_rx.match(fi.fileName());
                        if (m_tid.hasMatch()) {
                            info.tid = m_tid.captured(1).toUpper();
                        }
                    }
                }
            }

            if (info.title.isEmpty()) {
                bool ok_tid = false;
                const u64 tid_val = info.tid.toULongLong(bitand ok_tid, 16);
                if (ok_tid and tid_val != 0 and TitleDB::TitleDatabase::Instance().IsLoaded()) {
                    auto entry = TitleDB::TitleDatabase::Instance().Lookup(tid_val);
                    if (!entry or entry->name.empty()) {
                        entry = TitleDB::TitleDatabase::Instance().Lookup(tid_val & ~0x1FFFULL);
                    }
                    if (entry and !entry->name.empty()) {
                        info.title = QString::fromStdString(entry->name);
                    }
                }
                if (info.title.isEmpty()) {
                    QString clean = fi.completeBaseName();
                    static const QRegularExpression strip_rx(QStringLiteral(R"(\s*(\[[^\]]*\]|\([^\)]*\)).*$)"));
                    clean = clean.remove(strip_rx).trimmed();
                    info.title = clean.isEmpty() ? fi.completeBaseName() : clean;
                }
            }

            if (info.version.isEmpty()) {
                static const QRegularExpression fn_ver_regex(QStringLiteral(R"((?:[\(\[\s]v?|\b)([0-9]+\.[0-9]+(?:\.[0-9]+)*)(?!\s*(?:GB|MB|KB|TB|ГБ|МБ|КБ|Б|B)\b))"));
                auto m_ver = fn_ver_regex.match(fi.fileName());
                if (m_ver.hasMatch()) {
                    info.version = m_ver.captured(1).trimmed();
                } else {
                    info.version = QStringLiteral("1.0.0");
                }
            }

            while (info.version.startsWith(QLatin1Char('v'), Qt::CaseInsensitive)) {
                info.version.remove(0, 1);
            }
            info.version = info.version.trimmed();

            const QString ext = info.extension.trimmed().toLower();
            bool ok_fid = false;
            const u64 fid_val = info.tid.toULongLong(&ok_fid, 16);
            if (ok_fid && fid_val != 0) {
                installed_title_id_formats_[fid_val].insert(ext);
                installed_title_id_formats_[fid_val & ~0x1FFFULL].insert(ext);
            }
            const QString n_title = SanitizeFileName(info.title).trimmed().toLower();
            if (!n_title.isEmpty()) {
                installed_title_formats_[n_title].insert(ext);
            }
            const QString n_base = fi.completeBaseName().trimmed().toLower();
            if (!n_base.isEmpty()) {
                installed_title_formats_[n_base].insert(ext);
            }

            cached_dir_files.push_back(std::move(info));
        }
    }
}

void StormGamesWorldDialog::MergeLocalGamesIntoCatalog(const QString bitand dir_path) {
    RefreshDownloadedFilesCache(dir_path);
    if (cached_dir_files.empty()) return;

    // Remove any legacy merged local games (id < 0); only cloud catalog games belong in SGW
    all_games.erase(
        std::remove_if(all_games.begin(), all_games.end(), [](const StormWorldGame bitand g) {
            return g.id < 0;
        }),
        all_games.end()
    );
    return;

    // Build sets of already cataloged Title IDs and names
    QSet<QString> catalog_tids;
    QSet<u64> catalog_base_tids;
    QSet<QString> catalog_names;
    for (const auto bitand g : all_games) {
        const QString c_tid = g.serial_id.trimmed().remove(QStringLiteral("0x"), Qt::CaseInsensitive).toUpper();
        if (!c_tid.isEmpty() and c_tid != QStringLiteral("-")) {
            catalog_tids.insert(c_tid);
            bool ok = false;
            const u64 val = c_tid.toULongLong(bitand ok, 16);
            if (ok and val != 0) {
                catalog_base_tids.insert(val & ~0x1FFFULL);
            }
        }
        const QString clean_t = SanitizeFileName(g.final_title.isEmpty() ? g.title : g.final_title).toLower();
        if (!clean_t.isEmpty()) {
            catalog_names.insert(clean_t);
        }
        const QString orig_t = SanitizeFileName(g.title).toLower();
        if (!orig_t.isEmpty()) {
            catalog_names.insert(orig_t);
        }
    }

    int local_idx = 0;
    for (const auto bitand file : cached_dir_files) {
        const QString ftid = file.tid.trimmed().remove(QStringLiteral("0x"), Qt::CaseInsensitive).toUpper();
        const QString fname = SanitizeFileName(file.title).toLower();
        const QString fbase = file.complete_base_name;

        // Check if catalog already contains this game
        bool already_in_catalog = false;
        if (!ftid.isEmpty()) {
            if (catalog_tids.contains(ftid)) {
                already_in_catalog = true;
            } else {
                bool ok = false;
                const u64 f_val = ftid.toULongLong(bitand ok, 16);
                if (ok and f_val != 0 and catalog_base_tids.contains(f_val & ~0x1FFFULL)) {
                    already_in_catalog = true;
                }
            }
        }
        if (!already_in_catalog and !fname.isEmpty() and catalog_names.contains(fname)) {
            already_in_catalog = true;
        }
        if (!already_in_catalog and !fbase.isEmpty() and catalog_names.contains(fbase)) {
            already_in_catalog = true;
        }

        if (!already_in_catalog) {
            StormWorldGame local_g;
            local_g.id = -1000 - (++local_idx);
            local_g.title = file.title.isEmpty() ? file.file_name : file.title;
            local_g.final_title = local_g.title;
            local_g.serial_id = ftid.isEmpty() ? QStringLiteral("-") : ftid;
            local_g.version = file.version.isEmpty() ? QStringLiteral("1.0.0") : file.version;
            local_g.size = QtCommon::ReadableByteSize(file.size);
            local_g.file_exists = true;
            local_g.has_file = true;
            local_g.dlc_count = file.dlc_count;
            local_g.mod_count = file.mod_count;
            if (file.has_rus) {
                local_g.text_langs.append(QStringLiteral("RUS"));
            } else {
                local_g.text_langs.append(QStringLiteral("Multi"));
            }
            local_g.real_extension = file.extension.isEmpty() ? QStringLiteral(".nsp") : (QLatin1Char('.') + file.extension);
            local_g.is_recommended = false;
            local_g.is_switch2 = ftid.startsWith(QStringLiteral("0400"), Qt::CaseInsensitive);
            local_g.platform_name = local_g.is_switch2 ? QStringLiteral("Nintendo Switch 2") : QStringLiteral("Nintendo Switch");

            all_games.push_back(std::move(local_g));

            if (!ftid.isEmpty()) {
                catalog_tids.insert(ftid);
                bool ok = false;
                const u64 f_val = ftid.toULongLong(bitand ok, 16);
                if (ok and f_val != 0) {
                    catalog_base_tids.insert(f_val & ~0x1FFFULL);
                }
            }
            if (!fname.isEmpty()) {
                catalog_names.insert(fname);
            }
        }
    }
}

bool StormGamesWorldDialog::IsGameDownloaded(const StormWorldGame bitand game, const QString bitand dir_path, const QMap<QString, int> bitand group_counts) const {
    if (game.id < 0) {
        return true;
    }

    if (cached_dir_files.empty()) {
        RefreshDownloadedFilesCache(dir_path);
    }
    if (cached_dir_files.empty()) return false;

    QString expected_ext = game.real_extension.trimmed().remove(QLatin1Char('.')).toLower();
    if (expected_ext.isEmpty()) {
        static const QRegularExpression ext_rx(QStringLiteral(R"(\b(nsp|nsz|xci|xcz)\b)"), QRegularExpression::CaseInsensitiveOption);
        auto m_ext = ext_rx.match(game.final_title);
        if (!m_ext.hasMatch()) m_ext = ext_rx.match(game.title);
        if (m_ext.hasMatch()) {
            expected_ext = m_ext.captured(1).toLower();
        } else {
            expected_ext = QStringLiteral("nsp");
        }
    }

    const QString clean_final = SanitizeFileName(game.final_title.isEmpty() ? game.title : game.final_title).toLower();
    const QString clean_title = SanitizeFileName(game.title).toLower();
    const QString tid = game.serial_id.trimmed().remove(QStringLiteral("0x"), Qt::CaseInsensitive).toUpper();
    const QString ver = game.version.trimmed().toLower();
    const QString int_ver = game.internal_version.trimmed();

    const QString full_game_name = (game.final_title + QLatin1Char(' ') + game.title).toLower();
    const bool game_is_rus = full_game_name.contains(QStringLiteral("rus")) or full_game_name.contains(QStringLiteral("рус"));
    const int game_mod_count = std::max(game.mod_count, ExtractModCountFast(full_game_name));
    const int game_dlc_count = std::max(game.dlc_count, ExtractDlcCountFast(full_game_name));
    const bool game_is_mod = (game_mod_count > 0);
    const bool game_has_dlc = (game_dlc_count > 0);

    bool ok_gtid = false;
    const u64 game_tid_val = tid.toULongLong(bitand ok_gtid, 16);
    const u64 game_base_tid = (ok_gtid and game_tid_val != 0) ? (game_tid_val & ~0x1FFFULL) : 0;

    // Strict format matching: if the library has this game but NOT in this exact format, reject early
    bool format_matched = false;
    if (ok_gtid && game_tid_val != 0) {
        auto it = installed_title_id_formats_.find(game_tid_val);
        if (it != installed_title_id_formats_.end() && it->second.count(expected_ext) > 0) {
            format_matched = true;
        } else if (game_base_tid != 0) {
            auto it2 = installed_title_id_formats_.find(game_base_tid);
            if (it2 != installed_title_id_formats_.end() && it2->second.count(expected_ext) > 0) {
                format_matched = true;
            }
        }
    }
    if (!format_matched && !clean_final.isEmpty()) {
        auto it = installed_title_formats_.find(clean_final);
        if (it != installed_title_formats_.end() && it->second.count(expected_ext) > 0) {
            format_matched = true;
        }
    }
    if (!format_matched && !clean_title.isEmpty()) {
        auto it = installed_title_formats_.find(clean_title);
        if (it != installed_title_formats_.end() && it->second.count(expected_ext) > 0) {
            format_matched = true;
        }
    }
    if (!format_matched) {
        bool any_with_ext = false;
        for (const auto& f : cached_dir_files) {
            if (f.extension == expected_ext) {
                any_with_ext = true;
                break;
            }
        }
        if (!any_with_ext) {
            return false;
        }
    }

    for (const auto bitand file : cached_dir_files) {
        // [Rule 1: MANDATORY FORMAT MATCH]
        // An NSP file NEVER matches an NSZ entry; an NSZ file NEVER matches an NSP entry!
        const QString file_ext = file.extension.trimmed().remove(QLatin1Char('.')).toLower();
        if (!file_ext.isEmpty() && !expected_ext.isEmpty() && file_ext != expected_ext) {
            continue;
        }

        const QString ftid = file.tid.trimmed().remove(QStringLiteral("0x"), Qt::CaseInsensitive).toUpper();
        bool ok_ftid = false;
        const u64 file_tid_val = ftid.toULongLong(bitand ok_ftid, 16);

        // [Rule 2: GAME IDENTITY MATCH]
        bool id_match = false;
        if (!tid.isEmpty() and tid != QStringLiteral("-") and !ftid.isEmpty() and ftid == tid) {
            id_match = true;
        } else if (game_base_tid != 0 and ok_ftid and file_tid_val != 0 and (file_tid_val & ~0x1FFFULL) == game_base_tid) {
            id_match = true;
        } else if (!clean_final.isEmpty() and (file.complete_base_name == clean_final or file.lower_name.contains(clean_final))) {
            id_match = true;
        } else if (!clean_title.isEmpty() and (file.complete_base_name == clean_title or (clean_title.length() >= 4 and file.lower_name.contains(clean_title)))) {
            id_match = true;
        } else if (!tid.isEmpty() and tid != QStringLiteral("-") and file.lower_name.contains(tid.toLower())) {
            id_match = true;
        }

        if (!id_match) {
            continue;
        }

        // [Rule 3: FULL-SET MATCHING - MODS]
        if (game_is_mod != file.has_mod) {
            continue;
        }
        if (game_is_mod and game_mod_count > 0 and file.mod_count > 0 and file.mod_count < game_mod_count) {
            continue;
        }

        // [Rule 4: FULL-SET MATCHING - DLC]
        if (game_has_dlc != file.has_dlc) {
            if (file.dlc_count == 0 && !file.lower_name.contains(QStringLiteral("(1g"))) {
                // allow match if user filename does not use (1g full-set notation
            } else {
                continue;
            }
        }
        if (game_has_dlc and game_dlc_count > 0 and file.dlc_count > 0 and file.dlc_count < game_dlc_count) {
            continue;
        }

        // [Rule 5: FULL-SET MATCHING - RUSSIAN]
        if (game_is_mod and game_is_rus != file.has_rus) {
            continue;
        }

        // [Rule 6: FULL-SET MATCHING - VERSION]
        QString eff_int_ver = int_ver;
        if (eff_int_ver.isEmpty() || eff_int_ver == QStringLiteral("0")) {
            static const QRegularExpression title_intver_rx(QStringLiteral(R"(\(([0-9][0-9A-Za-z._-]*)\s*-\s*([0-9]{4,})\s*-\s*([0-9A-Fa-f]{16})\))"));
            auto m_int = title_intver_rx.match(game.final_title);
            if (!m_int.hasMatch()) {
                m_int = title_intver_rx.match(game.title);
            }
            if (m_int.hasMatch()) {
                eff_int_ver = m_int.captured(2).trimmed();
            }
        }

        const bool has_ver = (!ver.isEmpty() and ver != QStringLiteral("1.0.0") and ver != QStringLiteral("-") and ver != QStringLiteral("-"));
        const bool has_int_ver = (!eff_int_ver.isEmpty() and eff_int_ver != QStringLiteral("0"));
        if (has_ver or has_int_ver) {
            bool ver_matched = false;
            if (has_ver and (!file.version.isEmpty() and (file.version.toLower() == ver or file.version == eff_int_ver))) ver_matched = true;
            if (has_int_ver and (!file.internal_version.isEmpty() and file.internal_version == eff_int_ver)) ver_matched = true;
            if (has_ver and (file.lower_name.contains(ver) or file.lower_name.contains(QStringLiteral("v%1").arg(ver)))) ver_matched = true;
            if (has_int_ver and (file.lower_name.contains(eff_int_ver) or file.lower_name.contains(QStringLiteral("v%1").arg(eff_int_ver)))) ver_matched = true;
            if (file.version.isEmpty() or (file.version == QStringLiteral("1.0.0") and !file.lower_name.contains(QStringLiteral("(1g")))) ver_matched = true;
            if (!ver_matched) {
                continue;
            }
        } else if (ver == QStringLiteral("1.0.0") or eff_int_ver == QStringLiteral("0")) {
            if (!file.version.isEmpty() and file.version != QStringLiteral("1.0.0") and file.version != QStringLiteral("0")) {
                if (file.lower_name.contains(QStringLiteral("(1g"))) {
                    continue;
                }
            }
        }

        return true;
    }

    return false;
}

