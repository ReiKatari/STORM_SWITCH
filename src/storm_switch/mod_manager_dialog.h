// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <memory>
#include <string>
#include <vector>
#include <QDialog>
#include <QTableWidget>
#include "common/common_types.h"
#include "common/polyfill_thread.h"

namespace Core {
class System;
}

class ConfigureGameBananaMods;
class QCheckBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTabWidget;
class QProgressBar;

struct ModEntryInfo {
    QString name;
    QString path;
    bool enabled{true};
    QString type;
    int priority{1};
    QString conflict_warning;
    qulonglong size_bytes{0};
    std::vector<std::string> relative_files;
};

class ModManagerDialog : public QDialog {
    Q_OBJECT

public:
    explicit ModManagerDialog(QWidget* parent, Core::System& system, u64 title_id,
                              const QString& game_path, const QString& game_name);
    ~ModManagerDialog() override;

protected:
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;

private slots:
    void OnMoveUp();
    void OnMoveDown();
    void OnAddFolder();
    void OnAddZip();
    void OnDeleteMod();
    void OnOpenModFolder();
    void OnGenerateAutoPatch();
    void OnItemChanged(QTableWidgetItem* item);
    void OnApplyAndClose();
    void OnCnxBrowseSource();
    void OnCnxBrowseIcon();
    void OnCnxSaveConfig();
    void OnCnxLoadConfig();
    void OnCnxBuildInstaller();

private:
    void SetupPriorityTab(QWidget* tab);
    void SetupCnxBuilderTab(QWidget* tab);
    void RefreshModsList();
    void DetectConflicts();
    void SavePriorities();
    void InstallDroppedPath(const QString& path);

    Core::System& system;
    u64 title_id{0};
    QString game_path;
    QString game_name;

    QTabWidget* tab_widget{nullptr};
    ConfigureGameBananaMods* gamebanana_tab{nullptr};

    QTableWidget* mod_table{nullptr};
    QPushButton* btn_up{nullptr};
    QPushButton* btn_down{nullptr};
    QPushButton* btn_delete{nullptr};
    QLabel* conflict_summary_lbl{nullptr};

    // CNX17 Mod & Forwarder Auto-Installer Builder widgets
    QLineEdit* cnx_source_edit{nullptr};
    QLineEdit* cnx_tid_edit{nullptr};
    QLineEdit* cnx_name_edit{nullptr};
    QLineEdit* cnx_author_edit{nullptr};
    QLineEdit* cnx_version_edit{nullptr};
    QLineEdit* cnx_icon_edit{nullptr};
    QLabel* cnx_icon_preview{nullptr};
    QCheckBox* cnx_overwrite_chk{nullptr};
    QCheckBox* cnx_deploy_sdmc_chk{nullptr};
    QLabel* cnx_status_lbl{nullptr};
    QProgressBar* cnx_progress_bar{nullptr};
    QPushButton* btn_build{nullptr};

    std::vector<ModEntryInfo> mods_list;
    std::jthread cnx_build_thread;
};
