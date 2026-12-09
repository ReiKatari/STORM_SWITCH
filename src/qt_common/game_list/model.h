#include <unordered_set>
// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <memory>
#include <QFileSystemWatcher>
#include <QStandardItemModel>
#include <QStringList>
#include <QTimer>
#include <QVector>

#include "common/common_types.h"
#include "frontend_common/play_time_manager.h"
#include "qt_common/config/uisettings.h"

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
    void DonePopulating(const QStringList& watch_list);

    void PopulateAsync(QVector<UISettings::GameDir>& game_dirs);
    void CancelPopulate();
    void WorkerEvent();

    bool IsEmpty() const;

    void ToggleFavorite(u64 program_id);

    void RefreshGameDirectory();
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
    void Repopulate();

    bool m_flat = false;
    bool m_list_shown = false;
    std::unordered_set<std::string> m_existing_full_paths;
    std::unordered_set<std::string> m_confirmed_full_paths;

    std::shared_ptr<FileSys::VfsFilesystem> vfs;
    FileSys::ManualContentProvider* provider;
    const PlayTime::PlayTimeManager& play_time_manager;
    Core::System& system;

    std::unique_ptr<GameListWorker> current_worker;
    QFileSystemWatcher* watcher = nullptr;
    QFileSystemWatcher* external_watcher = nullptr;
    QTimer* refresh_timer = nullptr;
};
