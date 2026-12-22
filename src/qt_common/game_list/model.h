#pragma once

#include <atomic>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <QFileSystemWatcher>
#include <QStandardItemModel>
#include <QStringList>
#include <QTimer>
#include <QVector>

#include "common/common_types.h"
#include "frontend_common/play_time_manager.h"
#include "qt_common/config/uisettings.h"
#include "qt_common/game_list/game_dir_diagnostics.h"
#include "qt_common/game_list/game_list_p.h"

namespace Core {
class System;
}

class GameListDir;
class GameListWorker;
class QStandardItem;

namespace FileSys {
class ManualContentProvider;
class VfsFilesystem;
} // namespace FileSys

class GameListModel : public QStandardItemModel {
    Q_OBJECT

public:
    enum Column {
        COLUMN_NAME,
        COLUMN_FILE_TYPE,
        COLUMN_SIZE,
        COLUMN_PLAY_TIME,
        COLUMN_ADD_ONS,
        COLUMN_COUNT,
    };

    explicit GameListModel(std::shared_ptr<FileSys::VfsFilesystem> vfs_,
                           FileSys::ManualContentProvider* provider_,
                           const PlayTime::PlayTimeManager& play_time_manager_,
                           Core::System& system_, QObject* parent = nullptr);
    ~GameListModel() override;

    void AddDirEntry(GameListDir* entry_items);
    void AddEntry(const QList<QStandardItem*>& entry_items, GameListDir* parent);
    void DonePopulating(const QStringList& watch_list,
                        std::vector<GameListDirUtil::RomSnapshotEntry> rom_snapshot = {},
                        bool completed = true,
                        GameDirDiagnostics diagnostics = {});
    const GameDirDiagnostics& GetLastDiagnostics() const {
        return m_last_diagnostics;
    }

    void PopulateAsync(QVector<UISettings::GameDir>& game_dirs);
    void CancelPopulate();
    void WorkerEvent();

    bool RefreshTitle(u64 program_id, bool refresh_addons = false);
    void NotifyAllRowsDataChanged();

    bool IsEmpty() const;

    void ToggleFavorite(u64 program_id);

    void RefreshGameDirectory(const QString& changed_dir = {});
    void RefreshExternalContent();
    void ResetExternalWatcher();

    void RetranslateUI();

    QFileSystemWatcher* GetWatcher() const;

    void SetFlat(bool flat);

    bool LoadFromCache(const QVector<UISettings::GameDir>& game_dirs);
    void SortGames(int sort_mode);

signals:
    void ShowList(bool show);
    void StatusMessage(const QString& msg);
    void PopulatingCompleted(const QStringList& watch_list);
    void PopulatingStarted();
    void SaveConfig();

private:
    friend class GameListWorker;

    void AddFavorite(u64 program_id);
    void RemoveFavorite(u64 program_id);
    void OnRefreshTimerTimeout();
    void Repopulate();

    bool m_flat = false;
    bool m_list_shown = false;
    bool m_refresh_factories = false;
    bool m_has_chrome_rows = false;
    bool m_worker_running = false;
    bool m_pending_watcher_recheck = false;
    bool m_external_content_dirty = false;
    std::atomic<u64> m_snapshot_probe_gen{0};
    std::unordered_set<std::string> m_existing_canonical_paths;
    std::unordered_set<std::string> m_confirmed_canonical_paths;
    std::vector<GameListDirUtil::RomSnapshotEntry> m_last_rom_snapshot;
    std::vector<GameListDirUtil::RomSnapshotEntry> m_last_ext_snapshot;
    GameDirDiagnostics m_last_diagnostics;
    std::vector<std::string> m_watched_external_dirs;
    std::unordered_map<GameListDir*, GameListDir*> m_dir_redirects;

    std::shared_ptr<FileSys::VfsFilesystem> vfs;
    FileSys::ManualContentProvider* provider;
    const PlayTime::PlayTimeManager& play_time_manager;
    Core::System& system;

    std::unique_ptr<GameListWorker> current_worker;
    QFileSystemWatcher* watcher = nullptr;
    QFileSystemWatcher* external_watcher = nullptr;
    QTimer* refresh_timer = nullptr;
};
