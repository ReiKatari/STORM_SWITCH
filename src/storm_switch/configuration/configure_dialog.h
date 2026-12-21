// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: 2016 Citra Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <memory>
#include <vector>
#include <QDialog>
#include "configuration/shared_widget.h"
#include "qt_common/config/shared_translation.h"
#include "qt_common/util/vk.h"
#include "storm_switch/configuration/configuration_shared.h"

namespace Core {
class System;
}

class ConfigureApplets;
class ConfigureAudio;
class ConfigureCpu;
class ConfigureDebugTab;
class ConfigureFilesystem;
class ConfigureGeneral;
class ConfigureGraphics;
class ConfigureGraphicsAdvanced;
class ConfigureGraphicsExtensions;
class ConfigureHotkeys;
class ConfigureInput;
class ConfigureProfileManager;
class ConfigureSystem;
class ConfigureNetwork;
class ConfigureUi;
class ConfigureWeb;

class HotkeyRegistry;
class QTimer;

namespace InputCommon {
class InputSubsystem;
}

namespace Ui {
class ConfigureDialog;
}

class ConfigureDialog : public QDialog {
    Q_OBJECT

public:
    explicit ConfigureDialog(QWidget* parent, HotkeyRegistry& registry_,
                             InputCommon::InputSubsystem* input_subsystem,
                             std::vector<VkDeviceInfo::Record>& vk_device_records,
                             Core::System& system_, bool enable_web_config = true);
    ~ConfigureDialog() override;

    void ApplyConfiguration();
    void ReloadAllTabs();
    void SetCategory(int category_index, int tab_index = 0);
    void ApplyDesignTheme();
    void DoApplyDesignTheme();

private slots:
    void OnLanguageChanged(const QString& locale);
    void OnThemeChanged(const QString& theme);

signals:
    void LanguageChanged(const QString& locale);
    void ThemeChanged(const QString& theme);
    void ExternalContentDirsChanged();
    void ConfigurationApplied();

private:
    void changeEvent(QEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void RetranslateUI();

    void HandleApplyButtonClicked();
    void SetupConflictBanner();
    void CheckConflicts();

    QWidget* m_conflict_banner{nullptr};
    QLabel* m_conflict_label{nullptr};
    QPushButton* m_conflict_fix_btn{nullptr};
    std::function<void()> m_conflict_current_fix;

    void SetConfiguration();
    void UpdateVisibleTabs();
    void PopulateSelectionList();
    void UpdateSelectorWidth();
    void EnsureCategoryConstructed(int category_index);
    void EnsureAllCategoriesConstructed();
    void FinalizeLazyTab(QWidget* tab);
    QList<QWidget*> GetTabsForCategory(int category_index) const;
    void RebuildSearchIndex();
    void RunSearchFilter();

    std::unique_ptr<Ui::ConfigureDialog> ui;
    HotkeyRegistry& registry;

    Core::System& system;
    std::unique_ptr<ConfigurationShared::Builder> builder;
    std::vector<ConfigurationShared::Tab*> tab_group;

    std::unique_ptr<ConfigureApplets> applets_tab;
    std::unique_ptr<ConfigureAudio> audio_tab;
    std::unique_ptr<ConfigureCpu> cpu_tab;
    std::unique_ptr<ConfigureDebugTab> debug_tab_tab;
    std::unique_ptr<ConfigureFilesystem> filesystem_tab;
    std::unique_ptr<ConfigureGeneral> general_tab;
    std::unique_ptr<ConfigureGraphicsAdvanced> graphics_advanced_tab;
    std::unique_ptr<ConfigureGraphicsExtensions> graphics_extensions_tab;
    std::unique_ptr<ConfigureUi> ui_tab;
    std::unique_ptr<ConfigureGraphics> graphics_tab;
    std::unique_ptr<ConfigureHotkeys> hotkeys_tab;
    std::unique_ptr<ConfigureInput> input_tab;
    std::unique_ptr<ConfigureNetwork> network_tab;
    std::unique_ptr<ConfigureProfileManager> profile_tab;
    std::unique_ptr<ConfigureSystem> system_tab;
    std::unique_ptr<ConfigureWeb> web_tab;

    std::vector<VkDeviceInfo::Record>& vk_records;
    InputCommon::InputSubsystem* m_input_subsystem{nullptr};
    bool m_enable_web_config{true};
    bool m_is_changing_language{false};
    bool m_theme_update_pending{false};
    struct SearchEntry {
        int cat_row{-1};
        int tab_idx{-1};
        bool is_shared{false};
        QString cat_name;
        QString tab_name;
        QString title;
        QString value;
        QString tooltip;
        QString full_blob;
        QWidget* widget{nullptr};
    };
    std::vector<SearchEntry> m_search_index;
    bool m_search_index_dirty{true};
    QPushButton* m_open_profiles_btn{nullptr};
    QPushButton* m_open_autoconfig_btn{nullptr};
    QPushButton* m_restore_defaults_btn{nullptr};
    QTimer* m_search_debounce_timer{nullptr};
    class QLineEdit* m_search_edit{nullptr};
    class QListWidget* m_search_results_list{nullptr};
    QWidget* m_highlighted_widget{nullptr};
    QString m_highlighted_prev_style{};

    bool eventFilter(QObject* watched, QEvent* event) override;
    void ClearSearchHighlight();
    void ActivateSearchResult(class QListWidgetItem* item);
    void OnRestoreDefaultsClicked();
    void OnSearchTextChanged(const QString& text);
};
