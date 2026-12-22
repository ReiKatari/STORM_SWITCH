// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QDir>
#include <QFileInfo>
#include <QMetaObject>
#include <QPointer>
#include <algorithm>
#include <unordered_map>
#include <unordered_set>
#include <QLocale>
#include <QIcon>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QThreadPool>

#include "common/logging.h"
#include "common/settings.h"
#include "core/core.h"
#include "core/file_sys/patch_manager.h"
#include "core/file_sys/registered_cache.h"
#include "core/hle/service/filesystem/filesystem.h"
#include "qt_common/config/uisettings.h"
#include "qt_common/qt_common.h"
#include "qt_common/util/game.h"

#include "qt_common/game_list/game_list_p.h"
#include "qt_common/game_list/model.h"
#include "qt_common/game_list/worker.h"

GameListModel::GameListModel(std::shared_ptr<FileSys::VfsFilesystem> vfs_,
                             FileSys::ManualContentProvider* provider_,
                             const PlayTime::PlayTimeManager& play_time_manager_,
                             Core::System& system_, QObject* parent)
    : QStandardItemModel{parent}, vfs{std::move(vfs_)}, provider{provider_},
      play_time_manager{play_time_manager_}, system{system_} {
    watcher = new QFileSystemWatcher(this);
    external_watcher = new QFileSystemWatcher(this);

    connect(watcher, &QFileSystemWatcher::directoryChanged, this,
            &GameListModel::RefreshGameDirectory);
    connect(external_watcher, &QFileSystemWatcher::directoryChanged, this,
            &GameListModel::RefreshExternalContent);

    refresh_timer = new QTimer(this);
    refresh_timer->setSingleShot(true);
    connect(refresh_timer, &QTimer::timeout, this, &GameListModel::OnRefreshTimerTimeout);

    ResetExternalWatcher();
    m_last_ext_snapshot = GameListDirUtil::CollectExternalSnapshot(Settings::values.external_content_dirs);

    insertColumns(0, COLUMN_COUNT);
    RetranslateUI();

    setSortRole(GameListItemPath::SortRole);
}

GameListModel::~GameListModel() = default;

bool GameListModel::LoadFromCache(const QVector<UISettings::GameDir>& game_dirs) {
    if (!UISettings::values.cache_game_list) {
        return false;
    }
    std::unordered_map<std::string, GameListWorker::CachedGameMetadata> cached_entries;
    if (!GameListWorker::ReadCachedMetadataEntries(cached_entries) || cached_entries.empty()) {
        return false;
    }

    struct ValidGameDir {
        std::size_t orig_index = 0;
        GameListItemType dir_type = GameListItemType::CustomDir;
        QString path;
        QString raw_path;
        bool deep_scan = false;
    };
    QVector<ValidGameDir> valid_dirs;
    valid_dirs.reserve(game_dirs.size());
    std::unordered_map<std::string, int> dir_slot_by_canon;
    for (int i = 0; i < game_dirs.size(); ++i) {
        const auto& gd = game_dirs[i];
        if (gd.path.empty()) {
            continue;
        }
        if (gd.path == "SDMC") {
            if (!dir_slot_by_canon.contains("SDMC")) {
                const QString p = QDir::cleanPath(
                    QString::fromStdString(Common::FS::GetEdenPathString(Common::FS::EdenPath::SDMCDir)));
                dir_slot_by_canon.emplace("SDMC", static_cast<int>(valid_dirs.size()));
                valid_dirs.append({static_cast<std::size_t>(i), GameListItemType::SdmcDir, p, p, true});
            }
        } else if (gd.path == "UserNAND") {
            if (!dir_slot_by_canon.contains("UserNAND")) {
                const QString p = QDir::cleanPath(QString::fromStdString(
                    Common::FS::PathToUTF8String(Common::FS::GetEdenPath(Common::FS::EdenPath::NANDDir) / "user")));
                dir_slot_by_canon.emplace("UserNAND", static_cast<int>(valid_dirs.size()));
                valid_dirs.append({static_cast<std::size_t>(i), GameListItemType::UserNandDir, p, p, true});
            }
        } else if (gd.path == "SysNAND") {
            if (!dir_slot_by_canon.contains("SysNAND")) {
                const QString p = QDir::cleanPath(QString::fromStdString(
                    Common::FS::PathToUTF8String(Common::FS::GetEdenPath(Common::FS::EdenPath::NANDDir) / "system")));
                dir_slot_by_canon.emplace("SysNAND", static_cast<int>(valid_dirs.size()));
                valid_dirs.append({static_cast<std::size_t>(i), GameListItemType::SysNandDir, p, p, true});
            }
        } else {
            const QString raw_q = QDir::cleanPath(QString::fromStdString(gd.path));
            QDir dir(raw_q);
            if (dir.exists()) {
                const QString canon_dir = QDir::cleanPath(dir.canonicalPath());
                const std::string norm_key = GameListItemPath::NormalizeCanonicalPath(canon_dir).toStdString();
                if (const auto it = dir_slot_by_canon.find(norm_key); it != dir_slot_by_canon.end()) {
                    valid_dirs[it->second].deep_scan = valid_dirs[it->second].deep_scan || gd.deep_scan;
                } else {
                    dir_slot_by_canon.emplace(norm_key, static_cast<int>(valid_dirs.size()));
                    valid_dirs.append({static_cast<std::size_t>(i), GameListItemType::CustomDir,
                                       canon_dir, raw_q, gd.deep_scan});
                }
            }
        }
    }
    if (valid_dirs.isEmpty()) {
        return false;
    }

    auto matches_dir = [](const QString& clean_file, const QString& parent_path,
                          const ValidGameDir& vd) -> bool {
        auto match_root = [&](const QString& root) -> bool {
            if (root.isEmpty()) {
                return false;
            }
            if (!vd.deep_scan) {
                return parent_path.compare(root, Qt::CaseInsensitive) == 0;
            }
            const QString prefix = root.endsWith(QLatin1Char('/')) ? root : (root + QLatin1Char('/'));
            return clean_file.startsWith(prefix, Qt::CaseInsensitive) ||
                   parent_path.compare(root, Qt::CaseInsensitive) == 0;
        };
        return match_root(vd.path) || (vd.raw_path != vd.path && match_root(vd.raw_path));
    };

    // Sort cached entries deterministically (mtime descending, path ascending) to match GameListWorker
    using CachedPair = std::pair<const std::string*, const GameListWorker::CachedGameMetadata*>;
    std::vector<CachedPair> sorted_cached;
    sorted_cached.reserve(cached_entries.size());
    for (const auto& [path_str, meta] : cached_entries) {
        sorted_cached.emplace_back(&path_str, &meta);
    }
    std::stable_sort(sorted_cached.begin(), sorted_cached.end(),
                     [](const CachedPair& a, const CachedPair& b) {
                         if (a.second->mtime != b.second->mtime) {
                             return a.second->mtime > b.second->mtime;
                         }
                         return *a.first < *b.first;
                     });

    std::vector<std::vector<QList<QStandardItem*>>> grouped_rows(valid_dirs.size());
    std::unordered_set<std::string> seen_keys;
    int loaded_count = 0;

    for (const auto& [path_ptr, meta_ptr] : sorted_cached) {
        const auto& path_str = *path_ptr;
        const auto& meta = *meta_ptr;
        if (!meta.is_bootable || meta.program_id == 0 || (meta.program_id & 0xFFF) != 0) {
            continue;
        }
        const QString qpath = QString::fromStdString(path_str);
        const QString clean_file_path = QDir::cleanPath(qpath);
        const int last_slash = clean_file_path.lastIndexOf(QLatin1Char('/'));
        QString parent_path = (last_slash != -1) ? clean_file_path.left(last_slash) : clean_file_path;
        if (parent_path.size() == 2 && parent_path[1] == QLatin1Char(':')) {
            parent_path += QLatin1Char('/');
        }

        int matched_slot = -1;
        for (int s = 0; s < valid_dirs.size(); ++s) {
            if (matches_dir(clean_file_path, parent_path, valid_dirs[s])) {
                matched_slot = s;
                break;
            }
        }
        if (matched_slot < 0) {
            continue;
        }

        const std::string canon_path = GameListItemPath::NormalizeCanonicalPath(qpath).toStdString();
        const std::string dedup_key = BuildGameListDedupKey(
            meta.program_id, meta.file_type_string, path_str, meta.file_version);
        if (canon_path.empty() || m_existing_canonical_paths.contains(canon_path) ||
            seen_keys.contains(dedup_key)) {
            continue;
        }
        seen_keys.insert(dedup_key);

        auto entry = MakeCachedGameListEntry(
            path_str, meta.name, meta.file_size, {}, QString::fromStdString(meta.file_type_string),
            meta.program_id, play_time_manager, QString::fromStdString(meta.patch_versions),
            QString::fromStdString(meta.file_version), QString::fromStdString(meta.addons_text));
        grouped_rows[static_cast<std::size_t>(matched_slot)].push_back(std::move(entry));
        m_existing_canonical_paths.insert(canon_path);
        loaded_count++;
    }

    if (loaded_count == 0) {
        return false;
    }

    if (m_flat) {
        for (auto& rows : grouped_rows) {
            for (auto& entry : rows) {
                invisibleRootItem()->appendRow(entry);
            }
        }
    } else {
        invisibleRootItem()->appendRow(new GameListFavorites());
        for (int s = 0; s < valid_dirs.size(); ++s) {
            auto& rows = grouped_rows[static_cast<std::size_t>(s)];
            const auto& vd = valid_dirs[s];
            if (vd.dir_type != GameListItemType::CustomDir && rows.empty()) {
                continue;
            }
            auto* dir_item = new GameListDir(
                const_cast<UISettings::GameDir&>(game_dirs[static_cast<qsizetype>(vd.orig_index)]),
                vd.dir_type);
            for (auto& entry : rows) {
                dir_item->appendRow(entry);
            }
            invisibleRootItem()->appendRow(dir_item);
        }
        invisibleRootItem()->appendRow(new GameListAddDir());
        m_has_chrome_rows = true;
        for (const auto id : std::as_const(UISettings::values.favorited_ids)) {
            AddFavorite(id);
        }
    }

    m_list_shown = true;
    emit ShowList(true);
    emit StatusMessage(tr("Обновление списка игр..."));
    return true;
}

void GameListModel::SortGames(int sort_mode) {
    switch (sort_mode) {
    case 0: // Name A-Z
        setSortRole(GameListItemPath::TitleRole);
        sort(0, Qt::AscendingOrder);
        break;
    case 1: // Name Z-A
        setSortRole(GameListItemPath::TitleRole);
        sort(0, Qt::DescendingOrder);
        break;
    case 2: // Play Time Descending
        setSortRole(GameListItemPath::PlayTimeRole);
        sort(0, Qt::DescendingOrder);
        break;
    case 3: // File Size Descending
        setSortRole(GameListItemPath::FileSizeBytesRole);
        sort(0, Qt::DescendingOrder);
        break;
    case 4: // Platform Descending (Switch 2 first)
        setSortRole(GameListItemPath::PlatformRole);
        sort(0, Qt::DescendingOrder);
        break;
    default:
        setSortRole(GameListItemPath::SortRole);
        sort(0, Qt::AscendingOrder);
        break;
    }
}

void GameListModel::PopulateAsync(QVector<UISettings::GameDir>& game_dirs) {
    if (refresh_timer) {
        refresh_timer->stop();
    }
    ++m_snapshot_probe_gen;
    emit PopulatingStarted();

    current_worker.reset();
    removeRows(0, rowCount());
    m_list_shown = false;
    m_has_chrome_rows = false;
    m_worker_running = true;
    m_pending_watcher_recheck = false;
    m_existing_canonical_paths.clear();
    m_confirmed_canonical_paths.clear();
    m_dir_redirects.clear();

    // 1. Fast Cache Hydration (<= 0.015s): show game cards/tree immediately!
    LoadFromCache(game_dirs);

    // 2. Incremental Background Rescan (with optional factory refresh off the UI thread)
    const bool do_refresh_factories = m_refresh_factories;
    m_refresh_factories = false;
    current_worker = std::make_unique<GameListWorker>(vfs, provider, game_dirs,
                                                      play_time_manager, system, do_refresh_factories);

    connect(current_worker.get(), &GameListWorker::DataAvailable, this, &GameListModel::WorkerEvent,
            Qt::QueuedConnection);

    QThreadPool::globalInstance()->start(current_worker.get());
}

void GameListModel::CancelPopulate() {
    if (refresh_timer) {
        refresh_timer->stop();
    }
    ++m_snapshot_probe_gen;
    m_pending_watcher_recheck = false;
    if (current_worker) {
        current_worker->Cancel();
    }
    m_worker_running = false;
}

void GameListModel::WorkerEvent() {
    current_worker->ProcessEvents(this);
}

bool GameListModel::RefreshTitle(u64 program_id, bool refresh_addons) {
    if (program_id == 0) {
        return false;
    }

    if (refresh_addons) {
        GameListWorker::InvalidateTitleCache(program_id);
        FileSys::PatchManager::ClearControlCache();
    }

    struct ResolvedAddons {
        bool valid{false};
        QString patch_versions;
        QString file_version;
        QString addons_text;
    };
    std::unordered_map<std::string, ResolvedAddons> resolved_by_path;
    const u64 play_time = play_time_manager.GetPlayTime(program_id);
    bool found_any = false;

    auto refresh_row = [&](QStandardItem* parent_item, int row) {
        if (!parent_item) {
            return;
        }
        auto* path_item = parent_item->child(row, COLUMN_NAME);
        if (!path_item) {
            return;
        }
        if (path_item->data(GameListItem::TypeRole).value<GameListItemType>() !=
            GameListItemType::Game) {
            return;
        }
        if (path_item->data(GameListItemPath::ProgramIdRole).toULongLong() != program_id) {
            return;
        }

        const QString full_path = path_item->data(GameListItemPath::FullPathRole).toString();
        path_item->setData(qulonglong(play_time), GameListItemPath::PlayTimeRole);
        path_item->setData(GameListItemPath::HasCustomConfigOnDisk(program_id, full_path),
                           GameListItemPath::HasCustomConfigRole);

        if (auto* pt_item = parent_item->child(row, COLUMN_PLAY_TIME)) {
            pt_item->setData(
                QString::fromStdString(
                    PlayTime::PlayTimeManager::GetReadablePlayTime(play_time)),
                Qt::DisplayRole);
            pt_item->setData(qulonglong(play_time), GameListItemPlayTime::PlayTimeRole);
        }

        if (refresh_addons && !full_path.isEmpty()) {
            const std::string full_path_std = full_path.toStdString();
            auto it = resolved_by_path.find(full_path_std);
            if (it == resolved_by_path.end()) {
                ResolvedAddons meta;
                meta.valid = GameListWorker::ComputeTitleMetadata(
                    system, vfs, program_id, full_path_std, meta.patch_versions, meta.file_version,
                    meta.addons_text);
                it = resolved_by_path.emplace(full_path_std, std::move(meta)).first;
            }
            if (it->second.valid) {
                GameListItemPath::UpdatePatchMetadataOnItem(
                    path_item, full_path, program_id, it->second.patch_versions,
                    it->second.file_version);
                if (auto* addons_item = parent_item->child(row, COLUMN_ADD_ONS)) {
                    addons_item->setText(it->second.addons_text);
                    addons_item->setData(it->second.addons_text, GameListItem::SortRole);
                }
            }
        }

        const QModelIndex parent_idx =
            (parent_item == invisibleRootItem()) ? QModelIndex{} : parent_item->index();
        emit dataChanged(index(row, 0, parent_idx), index(row, COLUMN_COUNT - 1, parent_idx));
        found_any = true;
    };

    QStandardItem* root = invisibleRootItem();
    if (!root) {
        return false;
    }

    if (m_flat) {
        for (int row = 0; row < root->rowCount(); ++row) {
            refresh_row(root, row);
        }
    } else {
        for (int i = 0; i < root->rowCount(); ++i) {
            QStandardItem* folder = root->child(i, 0);
            if (!folder) {
                continue;
            }
            for (int row = 0; row < folder->rowCount(); ++row) {
                refresh_row(folder, row);
            }
        }
    }

    return found_any;
}

void GameListModel::NotifyAllRowsDataChanged() {
    QStandardItem* root = invisibleRootItem();
    if (!root) {
        return;
    }

    if (m_flat) {
        if (root->rowCount() > 0) {
            emit dataChanged(index(0, 0), index(root->rowCount() - 1, COLUMN_COUNT - 1));
        }
        return;
    }

    for (int i = 0; i < root->rowCount(); ++i) {
        QStandardItem* folder = root->child(i, 0);
        if (!folder || folder->rowCount() == 0) {
            continue;
        }
        const QModelIndex folder_idx = folder->index();
        emit dataChanged(index(0, 0, folder_idx),
                         index(folder->rowCount() - 1, COLUMN_COUNT - 1, folder_idx));
    }
}

void GameListModel::AddDirEntry(GameListDir* entry_items) {
    if (!entry_items) {
        return;
    }
    if (m_flat) {
        delete entry_items;
        return;
    }
    auto* root = invisibleRootItem();
    for (int i = 0; i < root->rowCount(); ++i) {
        auto* existing = root->child(i, 0);
        if (!existing || existing->type() != entry_items->type()) {
            continue;
        }
        if (entry_items->type() != static_cast<int>(GameListItemType::CustomDir) ||
            QDir::cleanPath(existing->data(Qt::DisplayRole).toString())
                    .compare(QDir::cleanPath(entry_items->data(Qt::DisplayRole).toString()),
                             Qt::CaseInsensitive) == 0) {
            m_dir_redirects[entry_items] = static_cast<GameListDir*>(existing);
            delete entry_items;
            return;
        }
    }
    if (m_has_chrome_rows && root->rowCount() > 0) {
        root->insertRow(root->rowCount() - 1, entry_items);
    } else {
        root->appendRow(entry_items);
    }
}

void GameListModel::AddEntry(const QList<QStandardItem*>& entry_items, GameListDir* parent) {
    if (entry_items.isEmpty()) return;
    const QString new_path = entry_items.first()->data(GameListItemPath::FullPathRole).toString();

    // Check if entry already exists in model using normalized canonical path - O(1)
    if (!new_path.isEmpty()) {
        QString canon_q = entry_items.first()->data(GameListItemPath::CanonicalPathRole).toString();
        if (canon_q.isEmpty()) {
            canon_q = GameListItemPath::NormalizeCanonicalPath(new_path);
        }
        const std::string s_canon = canon_q.toStdString();
        m_confirmed_canonical_paths.insert(s_canon);
        if (m_existing_canonical_paths.contains(s_canon)) {
            qDeleteAll(entry_items);
            return;
        }
        m_existing_canonical_paths.insert(s_canon);
    }

    if (m_flat) {
        invisibleRootItem()->appendRow(entry_items);
    } else {
        GameListDir* target = parent;
        if (const auto it = m_dir_redirects.find(parent); it != m_dir_redirects.end()) {
            target = it->second;
        }
        if (!target) {
            qDeleteAll(entry_items);
            return;
        }
        target->appendRow(entry_items);
    }
    if (!m_list_shown) {
        m_list_shown = true;
        emit ShowList(true);
    }
}

void GameListModel::DonePopulating(const QStringList& watch_list,
                                   std::vector<GameListDirUtil::RomSnapshotEntry> rom_snapshot,
                                   bool completed,
                                   GameDirDiagnostics diagnostics) {
    m_worker_running = false;
    m_last_diagnostics = std::move(diagnostics);
    if (completed) {
        m_last_rom_snapshot = std::move(rom_snapshot);
        m_last_ext_snapshot =
            GameListDirUtil::CollectExternalSnapshot(Settings::values.external_content_dirs);
    }

    auto prune_stale_rows = [this, completed](QStandardItem* container) {
        if (!container) {
            return;
        }
        for (int i = container->rowCount() - 1; i >= 0; --i) {
            auto* item = container->child(i);
            if (!item) {
                continue;
            }
            const QString full_path = item->data(GameListItemPath::FullPathRole).toString();
            if (full_path.isEmpty()) {
                continue;
            }
            QString canon_q = item->data(GameListItemPath::CanonicalPathRole).toString();
            if (canon_q.isEmpty()) {
                canon_q = GameListItemPath::NormalizeCanonicalPath(full_path);
            }
            const std::string canon_str = canon_q.toStdString();
            if (!m_confirmed_canonical_paths.contains(canon_str) &&
                (completed || !QFileInfo::exists(full_path) || !QFileInfo(full_path).isFile())) {
                m_existing_canonical_paths.erase(canon_str);
                container->removeRow(i);
            }
        }
    };

    if (!m_flat) {
        auto* root = invisibleRootItem();
        for (int i = 0; i < root->rowCount(); ++i) {
            auto* child = root->child(i, 0);
            if (!child) {
                continue;
            }
            const int t = child->type();
            if (t == static_cast<int>(GameListItemType::CustomDir) ||
                t == static_cast<int>(GameListItemType::SdmcDir) ||
                t == static_cast<int>(GameListItemType::UserNandDir) ||
                t == static_cast<int>(GameListItemType::SysNandDir)) {
                prune_stale_rows(child);
            }
        }
        if (!m_has_chrome_rows) {
            root->appendRow(new GameListAddDir());
            root->insertRow(0, new GameListFavorites());
            m_has_chrome_rows = true;
        }
        if (auto* fav = item(0); fav && fav->type() == static_cast<int>(GameListItemType::Favorites)) {
            fav->removeRows(0, fav->rowCount());
            for (const auto id : std::as_const(UISettings::values.favorited_ids)) {
                AddFavorite(id);
            }
        }
    } else {
        prune_stale_rows(invisibleRootItem());
    }

    m_dir_redirects.clear();
    m_list_shown = !IsEmpty();
    emit ShowList(m_list_shown);

    ResetExternalWatcher();
    emit StatusMessage(QString{});
    emit PopulatingCompleted(watch_list);

    if (m_pending_watcher_recheck) {
        m_pending_watcher_recheck = false;
        if (!UISettings::values.game_dirs.empty() && refresh_timer) {
            refresh_timer->start(1500);
        }
    }
}

bool GameListModel::IsEmpty() const {
    for (int i = 0; i < rowCount(); i++) {
        const QStandardItem* child = invisibleRootItem()->child(i);
        const auto type = static_cast<GameListItemType>(child->type());

        if (!child->hasChildren() &&
            (type == GameListItemType::SdmcDir || type == GameListItemType::UserNandDir ||
             type == GameListItemType::SysNandDir)) {
            invisibleRootItem()->removeRow(child->row());
            i--;
        }
    }

    return !invisibleRootItem()->hasChildren();
}

void GameListModel::ToggleFavorite(u64 program_id) {
    if (!UISettings::values.favorited_ids.contains(program_id)) {
        UISettings::values.favorited_ids.append(program_id);
        AddFavorite(program_id);
    } else {
        UISettings::values.favorited_ids.removeOne(program_id);
        RemoveFavorite(program_id);
    }
    emit SaveConfig();
}

void GameListModel::AddFavorite(u64 program_id) {
    auto* favorites_row = item(0);

    for (int i = 1; i < rowCount() - 1; i++) {
        const auto* folder = item(i);
        for (int j = 0; j < folder->rowCount(); j++) {
            if (folder->child(j)->data(GameListItemPath::ProgramIdRole).toULongLong() ==
                program_id) {
                QList<QStandardItem*> list;
                for (int k = 0; k < COLUMN_COUNT; k++) {
                    list.append(folder->child(j, k)->clone());
                }
                list[0]->setData(folder->child(j)->data(GameListItem::SortRole),
                                 GameListItem::SortRole);
                list[0]->setText(folder->child(j)->data(Qt::DisplayRole).toString());

                favorites_row->appendRow(list);
                return;
            }
        }
    }
}

void GameListModel::RemoveFavorite(u64 program_id) {
    auto* favorites_row = item(0);

    for (int i = 0; i < favorites_row->rowCount(); i++) {
        const auto* game = favorites_row->child(i);
        if (game->data(GameListItemPath::ProgramIdRole).toULongLong() == program_id) {
            favorites_row->removeRow(i);
            return;
        }
    }
}

void GameListModel::OnRefreshTimerTimeout() {
    if (QtCommon::system && QtCommon::system->IsPoweredOn()) {
        return;
    }
    if (m_worker_running) {
        m_pending_watcher_recheck = true;
        return;
    }
    if (UISettings::values.game_dirs.empty()) {
        return;
    }

    const u64 probe_gen = ++m_snapshot_probe_gen;
    QVector<UISettings::GameDir> dirs_copy = UISettings::values.game_dirs;
    std::vector<std::string> ext_dirs_copy = Settings::values.external_content_dirs;
    QPointer<GameListModel> self(this);

    QThreadPool::globalInstance()->start(
        [self, probe_gen, dirs_copy = std::move(dirs_copy),
         ext_dirs_copy = std::move(ext_dirs_copy)]() mutable {
            auto rom_snap = GameListDirUtil::CollectRomSnapshot(dirs_copy);
            auto ext_snap = GameListDirUtil::CollectExternalSnapshot(ext_dirs_copy);
            QMetaObject::invokeMethod(
                self,
                [self, probe_gen, rom_snap = std::move(rom_snap),
                 ext_snap = std::move(ext_snap)]() mutable {
                    if (!self || probe_gen != self->m_snapshot_probe_gen ||
                        self->m_worker_running) {
                        return;
                    }
                    if (QtCommon::system && QtCommon::system->IsPoweredOn()) {
                        return;
                    }
                    const bool rom_changed = (rom_snap != self->m_last_rom_snapshot);
                    const bool ext_changed =
                        self->m_external_content_dirty && (ext_snap != self->m_last_ext_snapshot);
                    self->m_external_content_dirty = false;
                    if (!rom_changed && !ext_changed) {
                        LOG_DEBUG(Frontend,
                                  "Directory change ignored: ROM snapshot unchanged ({} files).",
                                  rom_snap.size());
                        return;
                    }
                    if (ext_changed) {
                        QtCommon::Game::ResetMetadata(false);
                    }
                    self->Repopulate();
                },
                Qt::QueuedConnection);
        });
}

void GameListModel::Repopulate() {
    if (QtCommon::system && QtCommon::system->IsPoweredOn()) {
        LOG_INFO(Frontend, "Game emulation is active. Postponing game list reload to prevent I/O and VFS conflicts.");
        return;
    }
    LOG_INFO(Frontend, "Executing debounced game list reload.");
    current_worker.reset();
    m_refresh_factories = true;
    PopulateAsync(UISettings::values.game_dirs);
}

void GameListModel::RefreshGameDirectory(const QString& changed_dir) {
    if (QtCommon::system && QtCommon::system->IsPoweredOn()) {
        return;
    }
    if (!changed_dir.isEmpty() && GameListDirUtil::IsInternalEmulatorPath(changed_dir)) {
        return;
    }
    if (!UISettings::values.game_dirs.empty()) {
        if (m_worker_running) {
            m_pending_watcher_recheck = true;
            return;
        }
        if (!refresh_timer->isActive()) {
            LOG_DEBUG(Frontend, "Change detected in the games directory. Debouncing check (1.5s)...");
        }
        refresh_timer->start(1500);
    }
}

void GameListModel::RefreshExternalContent() {
    if (QtCommon::system && QtCommon::system->IsPoweredOn()) {
        return;
    }
    if (!UISettings::values.game_dirs.empty()) {
        m_external_content_dirty = true;
        if (m_worker_running) {
            m_pending_watcher_recheck = true;
            return;
        }
        if (!refresh_timer->isActive()) {
            LOG_DEBUG(Frontend, "External content changed. Debouncing check (1.5s)...");
        }
        refresh_timer->start(1500);
    }
}

void GameListModel::ResetExternalWatcher() {
    if (m_watched_external_dirs == Settings::values.external_content_dirs) {
        return;
    }
    m_watched_external_dirs = Settings::values.external_content_dirs;

    const QSignalBlocker blocker(external_watcher);
    auto watch_dirs = external_watcher->directories();
    if (!watch_dirs.isEmpty()) {
        external_watcher->removePaths(watch_dirs);
    }

    for (const std::string& dir : Settings::values.external_content_dirs) {
        const QString qdir = QString::fromStdString(dir);
        if (!qdir.isEmpty() && QDir(qdir).exists() && !GameListDirUtil::IsInternalEmulatorPath(qdir)) {
            external_watcher->addPath(qdir);
        }
    }
}

namespace {

QString GetColumnHeaderTitle(GameListModel::Column col) {
    std::string lang = UISettings::values.language.GetValue();
    if (lang.empty()) {
        lang = QLocale::system().name().toStdString();
    }

    if (lang.rfind("ru", 0) == 0 || lang.rfind("be", 0) == 0) {
        switch (col) {
        case GameListModel::COLUMN_NAME: return QStringLiteral("НАЗВАНИЕ");
        case GameListModel::COLUMN_FILE_TYPE: return QStringLiteral("ТИП ФАЙЛА");
        case GameListModel::COLUMN_SIZE: return QStringLiteral("РАЗМЕР");
        case GameListModel::COLUMN_PLAY_TIME: return QStringLiteral("ВРЕМЯ ИГРЫ");
        case GameListModel::COLUMN_ADD_ONS: return QStringLiteral("ДОПОЛНЕНИЯ");
        default: return {};
        }
    }
    if (lang.rfind("de", 0) == 0) {
        switch (col) {
        case GameListModel::COLUMN_NAME: return QStringLiteral("NAME");
        case GameListModel::COLUMN_FILE_TYPE: return QStringLiteral("DATEITYP");
        case GameListModel::COLUMN_SIZE: return QStringLiteral("GRÖSSE");
        case GameListModel::COLUMN_PLAY_TIME: return QStringLiteral("SPIELZEIT");
        case GameListModel::COLUMN_ADD_ONS: return QStringLiteral("ADD-ONS");
        default: return {};
        }
    }
    if (lang.rfind("fr", 0) == 0) {
        switch (col) {
        case GameListModel::COLUMN_NAME: return QStringLiteral("NOM");
        case GameListModel::COLUMN_FILE_TYPE: return QStringLiteral("TYPE DE FICHIER");
        case GameListModel::COLUMN_SIZE: return QStringLiteral("TAILLE");
        case GameListModel::COLUMN_PLAY_TIME: return QStringLiteral("TEMPS DE JEU");
        case GameListModel::COLUMN_ADD_ONS: return QStringLiteral("EXTENSIONS");
        default: return {};
        }
    }
    if (lang.rfind("es", 0) == 0) {
        switch (col) {
        case GameListModel::COLUMN_NAME: return QStringLiteral("NOMBRE");
        case GameListModel::COLUMN_FILE_TYPE: return QStringLiteral("TIPO DE ARCHIVO");
        case GameListModel::COLUMN_SIZE: return QStringLiteral("TAMAÑO");
        case GameListModel::COLUMN_PLAY_TIME: return QStringLiteral("TIEMPO DE JUEGO");
        case GameListModel::COLUMN_ADD_ONS: return QStringLiteral("COMPLEMENTOS");
        default: return {};
        }
    }
    if (lang.rfind("it", 0) == 0) {
        switch (col) {
        case GameListModel::COLUMN_NAME: return QStringLiteral("NOME");
        case GameListModel::COLUMN_FILE_TYPE: return QStringLiteral("TIPO DI FILE");
        case GameListModel::COLUMN_SIZE: return QStringLiteral("DIMENSIONE");
        case GameListModel::COLUMN_PLAY_TIME: return QStringLiteral("TEMPO DI GIOCO");
        case GameListModel::COLUMN_ADD_ONS: return QStringLiteral("COMPONENTI AGGIUNTIVI");
        default: return {};
        }
    }
    if (lang.rfind("pt", 0) == 0) {
        switch (col) {
        case GameListModel::COLUMN_NAME: return QStringLiteral("NOME");
        case GameListModel::COLUMN_FILE_TYPE: return QStringLiteral("TIPO DE ARQUIVO");
        case GameListModel::COLUMN_SIZE: return QStringLiteral("TAMANHO");
        case GameListModel::COLUMN_PLAY_TIME: return QStringLiteral("TEMPO DE JOGO");
        case GameListModel::COLUMN_ADD_ONS: return QStringLiteral("COMPLEMENTOS");
        default: return {};
        }
    }
    if (lang.rfind("zh", 0) == 0) {
        switch (col) {
        case GameListModel::COLUMN_NAME: return QStringLiteral("名称");
        case GameListModel::COLUMN_FILE_TYPE: return QStringLiteral("文件类型");
        case GameListModel::COLUMN_SIZE: return QStringLiteral("大小");
        case GameListModel::COLUMN_PLAY_TIME: return QStringLiteral("游玩时间");
        case GameListModel::COLUMN_ADD_ONS: return QStringLiteral("附加内容");
        default: return {};
        }
    }
    if (lang.rfind("ja", 0) == 0) {
        switch (col) {
        case GameListModel::COLUMN_NAME: return QStringLiteral("タイトル");
        case GameListModel::COLUMN_FILE_TYPE: return QStringLiteral("ファイル形式");
        case GameListModel::COLUMN_SIZE: return QStringLiteral("サイズ");
        case GameListModel::COLUMN_PLAY_TIME: return QStringLiteral("プレイ時間");
        case GameListModel::COLUMN_ADD_ONS: return QStringLiteral("追加コンテンツ");
        default: return {};
        }
    }
    if (lang.rfind("ko", 0) == 0) {
        switch (col) {
        case GameListModel::COLUMN_NAME: return QStringLiteral("이름");
        case GameListModel::COLUMN_FILE_TYPE: return QStringLiteral("파일 형식");
        case GameListModel::COLUMN_SIZE: return QStringLiteral("크기");
        case GameListModel::COLUMN_PLAY_TIME: return QStringLiteral("플레이 시간");
        case GameListModel::COLUMN_ADD_ONS: return QStringLiteral("추가 콘텐츠");
        default: return {};
        }
    }
    if (lang.rfind("hi", 0) == 0) {
        switch (col) {
        case GameListModel::COLUMN_NAME: return QStringLiteral("नाम");
        case GameListModel::COLUMN_FILE_TYPE: return QStringLiteral("फ़ाइल प्रकार");
        case GameListModel::COLUMN_SIZE: return QStringLiteral("आकार");
        case GameListModel::COLUMN_PLAY_TIME: return QStringLiteral("खेल का समय");
        case GameListModel::COLUMN_ADD_ONS: return QStringLiteral("अतिरिक्त सामग्री");
        default: return {};
        }
    }

    // Default: English
    switch (col) {
    case GameListModel::COLUMN_NAME: return QStringLiteral("NAME");
    case GameListModel::COLUMN_FILE_TYPE: return QStringLiteral("FILE TYPE");
    case GameListModel::COLUMN_SIZE: return QStringLiteral("SIZE");
    case GameListModel::COLUMN_PLAY_TIME: return QStringLiteral("PLAY TIME");
    case GameListModel::COLUMN_ADD_ONS: return QStringLiteral("ADD-ONS");
    default: return {};
    }
}

} // namespace

void GameListModel::RetranslateUI() {
    setHeaderData(COLUMN_NAME, Qt::Horizontal, GetColumnHeaderTitle(COLUMN_NAME));
    setHeaderData(COLUMN_FILE_TYPE, Qt::Horizontal, GetColumnHeaderTitle(COLUMN_FILE_TYPE));
    setHeaderData(COLUMN_SIZE, Qt::Horizontal, GetColumnHeaderTitle(COLUMN_SIZE));
    setHeaderData(COLUMN_PLAY_TIME, Qt::Horizontal, GetColumnHeaderTitle(COLUMN_PLAY_TIME));
    setHeaderData(COLUMN_ADD_ONS, Qt::Horizontal, GetColumnHeaderTitle(COLUMN_ADD_ONS));

    setHeaderData(COLUMN_NAME, Qt::Horizontal, Qt::AlignCenter, Qt::TextAlignmentRole);
    setHeaderData(COLUMN_FILE_TYPE, Qt::Horizontal, Qt::AlignCenter, Qt::TextAlignmentRole);
    setHeaderData(COLUMN_SIZE, Qt::Horizontal, Qt::AlignCenter, Qt::TextAlignmentRole);
    setHeaderData(COLUMN_PLAY_TIME, Qt::Horizontal, Qt::AlignCenter, Qt::TextAlignmentRole);
    setHeaderData(COLUMN_ADD_ONS, Qt::Horizontal, Qt::AlignCenter, Qt::TextAlignmentRole);
}

QFileSystemWatcher* GameListModel::GetWatcher() const {
    return watcher;
}

void GameListModel::SetFlat(bool flat) {
    m_flat = flat;
}
