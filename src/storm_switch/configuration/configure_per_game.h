// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2020 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <memory>
#include <string>
#include <vector>

#include <QDialog>
#include <QList>

#include "configuration/shared_widget.h"
#include "core/file_sys/vfs/vfs_types.h"
#include "frontend_common/config.h"
#include "qt_common/config/qt_config.h"
#include "qt_common/config/shared_translation.h"
#include "qt_common/util/vk.h"
#include "storm_switch/configuration/configuration_shared.h"

namespace Core {
class System;
}

namespace InputCommon {
class InputSubsystem;
}

class ConfigurePerGameAddons;
class ConfigureGameBananaMods;
class ConfigurePerGameAmiibo;
class ConfigurePerGameCheats;
class ConfigureAudio;
class ConfigureCpu;
class ConfigureGraphics;
class ConfigureGraphicsAdvanced;
class ConfigureGraphicsExtensions;
class ConfigureInputPerGame;
class ConfigureSystem;
class ConfigureNetwork;
class ConfigureApplets;

class QStackedWidget;
class QTabWidget;
class QTimer;
class QGraphicsScene;
class QLineEdit;
class QStandardItem;
class QStandardItemModel;
class QTreeView;
class QVBoxLayout;

namespace Ui {
class ConfigurePerGame;
}

class ConfigurePerGame : public QDialog {
    Q_OBJECT

public:
    // Cannot use std::filesystem::path due to https://bugreports.qt.io/browse/QTBUG-73263
    explicit ConfigurePerGame(QWidget* parent, u64 title_id_, const std::string& file_name,
                              std::vector<VkDeviceInfo::Record>& vk_device_records,
                              Core::System& system_);
    ~ConfigurePerGame() override;

    /// Save all button configurations to settings file
    void ApplyConfiguration();
    void SetupConflictBanner();
    void CheckConflicts();

    QWidget* m_conflict_banner{nullptr};
    QLabel* m_conflict_label{nullptr};
    QPushButton* m_conflict_fix_btn{nullptr};
    std::function<void()> m_conflict_current_fix;

    void LoadFromFile(FileSys::VirtualFile file_);

private:
    void changeEvent(QEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void RetranslateUI();

    void HandleApplyButtonClicked();
    void OnSearchTextChanged(const QString& text);
    void RunSearchFilter();
    void RefreshOverrideBadges();
    void EnsureGeneralSubTabConstructed(int tab_index);
    void EnsureCategoryConstructed(int category_index);
    void EnsureAllConstructed();
    void FinalizeLazyTab(QWidget* tab);

    void LoadConfiguration();

    std::unique_ptr<Ui::ConfigurePerGame> ui;
    FileSys::VirtualFile file;
    u64 title_id;
    std::string m_file_name;
    QString m_title_text;
    std::vector<VkDeviceInfo::Record>& m_vk_records;

    QGraphicsScene* scene;
    QLineEdit* m_search_edit{nullptr};
    QTimer* m_search_debounce_timer{nullptr};
    QPushButton* m_reset_hero_btn{nullptr};
    std::vector<QString> m_original_tab_titles;

    QStackedWidget* m_category_stack{nullptr};
    QTabWidget* m_general_tabs{nullptr};
    QTabWidget* m_system_tabs{nullptr};
    QTabWidget* m_graphics_tabs{nullptr};
    QTabWidget* m_audio_tabs{nullptr};
    QTabWidget* m_input_tabs{nullptr};
    QTabWidget* m_network_tabs{nullptr};

    std::unique_ptr<QtConfig> game_config;
    class QListWidget* m_selector_list{nullptr};
    void PopulateSelectionList();
    void UpdateVisibleTabs();

    Core::System& system;
    std::unique_ptr<ConfigurationShared::Builder> builder;
    std::shared_ptr<std::vector<ConfigurationShared::Tab*>> tab_group;

    std::unique_ptr<ConfigurePerGameAddons> addons_tab;
    std::unique_ptr<ConfigureGameBananaMods> gamebanana_tab;
    std::unique_ptr<ConfigurePerGameAmiibo> amiibo_tab;
    std::unique_ptr<ConfigurePerGameCheats> cheats_tab;
    std::unique_ptr<ConfigureAudio> audio_tab;
    std::unique_ptr<ConfigureCpu> cpu_tab;
    std::unique_ptr<ConfigureGraphicsAdvanced> graphics_advanced_tab;
    std::unique_ptr<ConfigureGraphicsExtensions> graphics_extensions_tab;
    std::unique_ptr<ConfigureGraphics> graphics_tab;
    std::unique_ptr<ConfigureInputPerGame> input_tab;
    std::unique_ptr<ConfigureSystem> system_tab;
    std::unique_ptr<ConfigureNetwork> network_tab;
    std::unique_ptr<ConfigureApplets> applets_tab;
};
