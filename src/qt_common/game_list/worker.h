// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2018 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <atomic>
#include <deque>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QRunnable>
#include <QString>

#include "common/thread.h"
#include "core/file_sys/registered_cache.h"
#include "frontend_common/play_time_manager.h"
#include "qt_common/config/uisettings.h"
#include "qt_common/game_list/game_dir_diagnostics.h"
#include "qt_common/game_list/game_list_p.h"

namespace Core {
class System;
}

class GameListDir;
class GameListModel;
class QStandardItem;

namespace FileSys {
class NCA;
class VfsFilesystem;
} // namespace FileSys

/**
 * Asynchronous worker object for populating the game list.
 * Communicates with other threads through Qt's signal/slot system.
 */
class GameListWorker : public QObject, public QRunnable {
    Q_OBJECT

public:
    struct CachedGameMetadata {
        u64 file_size = 0;
        u64 mtime = 0;
        u64 program_id = 0;
        std::string name;
        std::string file_type_string;
        std::string patch_versions;
        std::string file_version;
        std::string addons_text;
        bool is_bootable = false;
        u8 platform_flags = 0;
    };

    explicit GameListWorker(std::shared_ptr<FileSys::VfsFilesystem> vfs_,
                            FileSys::ManualContentProvider* provider_,
                            QVector<UISettings::GameDir>& game_dirs_,
                            const PlayTime::PlayTimeManager& play_time_manager_,
                            Core::System& system_,
                            bool refresh_factories_ = false);
    ~GameListWorker() override;

    /// Starts the processing of directory tree information.
    void run() override;

    /// Requests immediate cancellation of the background scanning process.
    void Cancel() {
        stop_requested.store(true);
    }

    /// Clears the process-wide in-memory game list metadata cache.
    static void ClearMemoryCache();

    /// Invalidates cached patch/version/addons metadata for a single title without touching others.
    static void InvalidateTitleCache(u64 program_id);

    /// Recomputes patch/version/addons metadata for a single title file and updates its cache entries.
    static bool ComputeTitleMetadata(Core::System& core_system,
                                     const std::shared_ptr<FileSys::VfsFilesystem>& vfs_fs,
                                     u64 program_id, const std::string& full_path,
                                     QString& out_patch_versions, QString& out_file_version,
                                     QString& out_addons_text);

    /// Returns the parsed metadata cache JSON object using a file-stat-keyed cache
    /// so UI hydration and background scan avoid parsing file_metadata_cache.json twice.
    static QJsonObject ReadCachedMetadataRoot();

    /// Fast binary metadata cache reader (falls back to ReadCachedMetadataRoot JSON if .bin missing).
    static bool ReadCachedMetadataEntries(
        std::unordered_map<std::string, CachedGameMetadata>& out_entries);

public:
    /**
     * Synchronously processes any events queued by the worker.
     *
     * AddDirEntry is called on the model for every discovered directory.
     * AddEntry is called on the model for every discovered program.
     * DonePopulating is called on the model when processing completes.
     */
    void ProcessEvents(GameListModel* model);

signals:
    void DataAvailable();

private:
    template <typename F>
    void RecordEvent(F&& func);

private:
    void AddTitlesToGameList(GameListDir* parent_dir);

    void ScanDirectory(const std::string& dir_path, bool deep_scan, GameListDir* parent_dir);

    std::shared_ptr<FileSys::VfsFilesystem> vfs;
    FileSys::ManualContentProvider* provider;
    QVector<UISettings::GameDir>& game_dirs;
    const PlayTime::PlayTimeManager& play_time_manager;

    QStringList watch_list;

    std::mutex lock;
    std::condition_variable cv;
    std::deque<std::function<void(GameListModel*)>> queued_events;
    std::atomic_bool stop_requested = false;
    Common::Event processing_completed;

    void LoadMetadataCache();
    void SaveMetadataCache();

    std::unordered_map<std::string, CachedGameMetadata> metadata_cache;
    std::unordered_set<std::string> emitted_entries;
    std::vector<GameListDirUtil::RomSnapshotEntry> rom_snapshot;
    GameDirDiagnosticsCollector diagnostics;
    bool metadata_cache_dirty = false;
    bool refresh_factories = false;

    Core::System& system;
};
