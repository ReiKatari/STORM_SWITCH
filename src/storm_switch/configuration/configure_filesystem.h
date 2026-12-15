// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2019 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <atomic>
#include <filesystem>
#include <memory>
#include <system_error>
#include <thread>
#include <QPointer>
#include <QWidget>

class QLineEdit;
class QProgressDialog;

namespace Ui {
class ConfigureFilesystem;
}

class ConfigureFilesystem : public QWidget {
    Q_OBJECT

public:
    explicit ConfigureFilesystem(QWidget* parent = nullptr);
    ~ConfigureFilesystem() override;

    void ApplyConfiguration();

private:
    void changeEvent(QEvent* event) override;

    void RetranslateUI();
    void SetConfiguration();

    enum class DirectoryTarget {
        NAND,
        SD,
        Save,
        Gamecard,
        Dump,
        Load,
    };

    void SetDirectory(DirectoryTarget target, QLineEdit* edit);
    void SetSaveDirectory();
    void PromptSaveMigration(const QString& from_path, const QString& to_path);
    void OnSaveMigrationFinished(const std::filesystem::path& source_save_dir,
                                 std::error_code copy_ec, bool was_cancelled);
    void CancelSaveMigration();
    void ResetMetadata();
    void UpdateEnabledControls();

    std::unique_ptr<Ui::ConfigureFilesystem> ui;
    bool m_migrating_saves{false};
    std::shared_ptr<std::atomic<bool>> m_migration_cancelled;
    std::jthread m_migration_thread;
    QPointer<QProgressDialog> m_migration_progress;
};
