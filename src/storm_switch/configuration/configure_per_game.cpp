#include "storm_switch/common/storm_design_engine.h"
#include <QApplication>
#include <QClipboard>
#include <QPainter>
#include <QPainterPath>
#include "frontend_common/play_time_manager.h"
#include "storm_switch/configuration/storm_ui_structure_helper.h"
#include "qt_common/config/setting_conflicts.h"
// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2020 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <filesystem>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <fmt/ranges.h>

#include <QAbstractButton>
#include <QAbstractScrollArea>
#include <QCheckBox>
#include <QComboBox>
#include <QFontMetrics>
#include <QGroupBox>
#include <QKeyEvent>
#include <QGuiApplication>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QScreen>
#include <QScrollArea>
#include <QString>
#include <QTabBar>
#include <QTimer>

#include "common/cityhash.h"
#include "common/fs/fs_util.h"
#include "common/fs/path_util.h"
#include "common/string_util.h"
#include "common/settings_enums.h"
#include "common/settings_input.h"
#include "configuration/shared_widget.h"
#include "core/core.h"
#include "core/file_sys/control_metadata.h"
#include "core/file_sys/patch_manager.h"
#include "core/file_sys/xts_archive.h"
#include "core/hle/service/game_fix_database.h"
#include "core/loader/loader.h"
#include "frontend_common/config.h"
#include "qt_common/config/uisettings.h"
#include "qt_common/qt_common.h"
#include "qt_common/util/vk.h"
#include "ui_configure_per_game.h"
#include "storm_switch/configuration/configuration_shared.h"
#include "storm_switch/configuration/configure_applets.h"
#include "storm_switch/configuration/configure_audio.h"
#include "storm_switch/configuration/configure_cpu.h"
#include "storm_switch/configuration/configure_graphics.h"
#include "storm_switch/configuration/configure_graphics_advanced.h"
#include "storm_switch/configuration/configure_graphics_extensions.h"
#include "storm_switch/configuration/configure_input_per_game.h"
#include "storm_switch/configuration/configure_network.h"
#include "storm_switch/configuration/configure_per_game.h"
#include <QListWidget>
#include "storm_switch/configuration/storm_ui_structure_helper.h"
#include "qt_common/config/setting_conflicts.h"
#include "storm_switch/configuration/configure_per_game_addons.h"
#include "storm_switch/configuration/configure_gamebanana_mods.h"
#include "storm_switch/configuration/configure_per_game_amiibo.h"
#include "storm_switch/configuration/configure_per_game_cheats.h"
#include "storm_switch/configuration/configure_system.h"
#include "storm_switch/util/util.h"

#include "storm_switch/common/storm_icons.h"
#include "storm_switch/common/storm_lang.h"
#include "storm_switch/common/storm_theme.h"
ConfigurePerGame::ConfigurePerGame(QWidget* parent, u64 title_id_, const std::string& file_name,
                                   std::vector<VkDeviceInfo::Record>& vk_device_records,
                                   Core::System& system_)
    : QDialog(parent), ui(std::make_unique<Ui::ConfigurePerGame>()), title_id{title_id_},
      m_file_name{file_name}, m_vk_records{vk_device_records}, system{system_},
      builder{std::make_unique<ConfigurationShared::Builder>(this, !system_.IsPoweredOn())},
      tab_group{std::make_shared<std::vector<ConfigurationShared::Tab*>>()} {
    setUpdatesEnabled(false);
    ConfigurationShared::SetCurrentPerGameTitleId(title_id_);
    const auto file_path = std::filesystem::path(Common::FS::ToU8String(file_name));
    const auto file_path_hash = Common::CityHash64(file_name.data(), file_name.size());
    const auto specific_config = fmt::format("{:016X}_{:016X}", title_id, file_path_hash);
    const auto legacy_config = title_id == 0 ? Common::FS::PathToUTF8String(file_path.filename())
                                             : fmt::format("{:016X}", title_id);

    std::filesystem::path custom_path = Common::FS::GetEdenPath(Common::FS::EdenPath::ConfigDir) / "custom";
    std::string config_file_name = specific_config;
    if (!std::filesystem::exists(custom_path / (specific_config + ".ini")) &&
        std::filesystem::exists(custom_path / (legacy_config + ".ini"))) {
        std::error_code ec;
        std::filesystem::copy_file(custom_path / (legacy_config + ".ini"), custom_path / (specific_config + ".ini"), std::filesystem::copy_options::skip_existing, ec);
    }
    game_config = std::make_unique<QtConfig>(config_file_name, Config::ConfigType::PerGameConfig);

    // Construct ONLY Add-Ons tab eagerly; GameBanana/Amiibo/Cheats/Applets and Categories 1..5
    // hydrate lazily on demand when the user selects them or searches.
    addons_tab = std::make_unique<ConfigurePerGameAddons>(system_, this);

    ui->setupUi(this);

    m_search_edit = new QLineEdit(this);
    m_search_edit->setObjectName(QStringLiteral("SettingsSearchEdit"));
    m_search_edit->setClearButtonEnabled(true);
    m_search_edit->setPlaceholderText(StormLang(
        QStringLiteral("Быстрый поиск настройки в свойствах игры (например: 21:9, 60 FPS, LSFG, Vulkan, память)..."),
        QStringLiteral("Quick search per-game settings (e.g. 21:9, 60 FPS, LSFG, Vulkan, memory)..."),
        QStringLiteral("Spiel-Einstellungen schnell suchen (z. B. 21:9, 60 FPS, LSFG, Vulkan, Speicher)..."),
        QStringLiteral("Recherche rapide des paramètres du jeu (ex. 21:9, 60 FPS, LSFG, Vulkan, mémoire)..."),
        QStringLiteral("快速搜索此游戏设置（例如：21:9、60 FPS、LSFG、Vulkan、内存）..."),
        QStringLiteral("ゲーム別設定をクイック検索（例：21:9、60 FPS、LSFG、Vulkan、メモリ）..."),
        QStringLiteral("بحث سريع في إعدادات اللعبة (مثل: 21:9، 60 FPS، LSFG، Vulkan، الذاكرة)..."),
        QStringLiteral("Búsqueda rápida de ajustes del juego (ej.: 21:9, 60 FPS, LSFG, Vulkan, memoria)...")));
    if (ui->verticalLayout_3) {
        ui->verticalLayout_3->insertWidget(0, m_search_edit);
    }
    m_search_debounce_timer = new QTimer(this);
    m_search_debounce_timer->setSingleShot(true);
    m_search_debounce_timer->setInterval(110);
    connect(m_search_debounce_timer, &QTimer::timeout, this, &ConfigurePerGame::RunSearchFilter);
    connect(m_search_edit, &QLineEdit::textChanged, this, &ConfigurePerGame::OnSearchTextChanged);
    m_search_edit->setProperty("stormSearchBox", true);
    ui->groupBox->setProperty("stormHeroCard", true);

    m_reset_hero_btn = new QPushButton(ui->groupBox);
    m_reset_hero_btn->setObjectName(QStringLiteral("ResetPerGameHeroButton"));
    m_reset_hero_btn->setText(StormLang(
        QStringLiteral("↺ Сбросить настройки игры"),
        QStringLiteral("↺ Reset Per-Game Overrides"),
        QStringLiteral("↺ Spieleinstellungen zurücksetzen"),
        QStringLiteral("↺ Réinitialiser les paramètres du jeu"),
        QStringLiteral("↺ 重置此游戏设置"),
        QStringLiteral("↺ ゲーム設定をリセット"),
        QStringLiteral("↺ استعادة إعدادات اللعبة"),
        QStringLiteral("↺ Restablecer ajustes del juego")));
    m_reset_hero_btn->setCursor(Qt::PointingHandCursor);
    m_reset_hero_btn->setToolTip(StormLang(
        QStringLiteral("Сбросить все индивидуальные настройки этой игры и вернуть глобальные настройки эмулятора"),
        QStringLiteral("Reset all custom settings for this game and revert to global emulator settings")));

    connect(m_reset_hero_btn, &QPushButton::clicked, this, [this, specific_config, legacy_config, custom_path]() {
        QMessageBox ask_box(this);
        ask_box.setWindowTitle(StormLang(QStringLiteral("Сброс настроек игры"), QStringLiteral("Reset Per-Game Settings")));
        ask_box.setText(StormLang(
            QStringLiteral("<b>Вы уверены, что хотите сбросить все индивидуальные настройки этой игры?</b><br><br>Игра будет использовать стандартные глобальные настройки эмулятора."),
            QStringLiteral("<b>Are you sure you want to reset all custom settings for this game?</b><br><br>The game will revert to global emulator settings.")));
        ask_box.setIcon(QMessageBox::Question);
        auto* ok_btn = ask_box.addButton(StormLang(QStringLiteral("Сбросить"), QStringLiteral("Reset")), QMessageBox::AcceptRole);
        ask_box.addButton(StormLang(QStringLiteral("Отмена"), QStringLiteral("Cancel")), QMessageBox::RejectRole);
        ask_box.exec();
        if (ask_box.clickedButton() == ok_btn) {
            std::error_code ec;
            std::filesystem::remove(custom_path / (specific_config + ".ini"), ec);
            std::filesystem::remove(custom_path / (legacy_config + ".ini"), ec);
            Settings::RestoreGlobalState(false);
            game_config = std::make_unique<QtConfig>(specific_config, Config::ConfigType::PerGameConfig);
            for (const auto tab : *tab_group) {
                tab->SetConfiguration();
            }
            ConfigurationShared::ReloadAllActiveWidgets();
            RefreshOverrideBadges();
            QMessageBox::information(this,
                StormLang(QStringLiteral("Настройки сброшены"), QStringLiteral("Settings Reset")),
                StormLang(QStringLiteral("Все индивидуальные настройки игры успешно сброшены к глобальным."),
                          QStringLiteral("All per-game custom overrides have been reset to global defaults.")));
        }
    });

    // Keep single clear Reset button in footer buttonBox to avoid duplicate Reset buttons
    m_reset_hero_btn->setVisible(false);



    m_selector_list = new QListWidget(this);
    m_selector_list->setObjectName(QStringLiteral("PerGameSelectorList"));
    m_selector_list->setProperty("stormList", true);
    m_selector_list->setIconSize(QSize(18, 18));
    m_selector_list->setMinimumWidth(220);
    ui->horizontalLayout->insertWidget(1, m_selector_list);

    // Hide legacy single tabWidget to prevent mutating clear()/addTab() glitches and overlapping
    ui->tabWidget->setVisible(false);
    ui->tabWidget->setEnabled(false);

    // Create stacked container with 6 dedicated category tab widgets (matching ConfigureDialog)
    m_category_stack = new QStackedWidget(this);
    m_category_stack->setObjectName(QStringLiteral("CategoryStack"));
    m_category_stack->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    ui->VerticalLayout->addWidget(m_category_stack);

    auto create_category_tab_widget = [this](const char* name) -> QTabWidget* {
        auto* tw = new QTabWidget(this);
        tw->setObjectName(QString::fromUtf8(name));
        tw->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        tw->setMinimumSize(320, 200);
        tw->setIconSize(QSize(18, 18));
        tw->tabBar()->setUsesScrollButtons(false);
        tw->tabBar()->setExpanding(false);
        QFont bold_font = font();
        bold_font.setBold(true);
        tw->tabBar()->setFont(bold_font);
        m_category_stack->addWidget(tw);
        return tw;
    };

    m_general_tabs = create_category_tab_widget("GeneralTabWidget");
    m_system_tabs = create_category_tab_widget("SystemTabWidget");
    m_graphics_tabs = create_category_tab_widget("GraphicsTabWidget");
    m_audio_tabs = create_category_tab_widget("AudioTabWidget");
    m_input_tabs = create_category_tab_widget("InputTabWidget");
    m_network_tabs = create_category_tab_widget("NetworkTabWidget");

    // Category 0: General (Add-Ons eager, remaining 4 subtabs lazy placeholders)
    m_general_tabs->addTab(addons_tab.get(), StormIcons::Get(StormIcons::IconId::SecAddons, 18), tr("Add-Ons"));
    m_general_tabs->addTab(new QWidget(m_general_tabs), StormIcons::Get(StormIcons::IconId::Mods, 18), StormLang(QStringLiteral("Моды GameBanana"), QStringLiteral("GameBanana Mods")));
    m_general_tabs->addTab(new QWidget(m_general_tabs), StormIcons::Get(StormIcons::IconId::TabAmiibo, 18), tr("Amiibo"));
    m_general_tabs->addTab(new QWidget(m_general_tabs), StormIcons::Get(StormIcons::IconId::Cheats, 18), StormLang(QStringLiteral("Читы"), QStringLiteral("Cheats")));
    m_general_tabs->addTab(new QWidget(m_general_tabs), StormIcons::Get(StormIcons::IconId::PackageBox, 18), StormLang(QStringLiteral("Апплеты"), QStringLiteral("Applets")));
    connect(m_general_tabs, &QTabWidget::currentChanged, this, &ConfigurePerGame::EnsureGeneralSubTabConstructed);

    PopulateSelectionList();
    connect(m_selector_list, &QListWidget::currentRowChanged, this, &ConfigurePerGame::UpdateVisibleTabs);
    connect(m_selector_list, &QListWidget::itemSelectionChanged, this, &ConfigurePerGame::UpdateVisibleTabs);
    m_selector_list->setCurrentRow(0);
    UpdateVisibleTabs();

    setFocusPolicy(Qt::ClickFocus);
    setWindowTitle(tr("Properties"));
    setSizeGripEnabled(true);
    for (auto* sa : findChildren<QScrollArea*>()) {
        sa->setWidgetResizable(true);
        sa->setFrameShape(QFrame::NoFrame);
        sa->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        sa->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        sa->setSizeAdjustPolicy(QAbstractScrollArea::AdjustIgnored);
        sa->setMinimumSize(200, 160);
    }
    if (ui->horizontalLayout && ui->groupBox) {
        const int gb_idx = ui->horizontalLayout->indexOf(ui->groupBox);
        if (gb_idx >= 0) {
            ui->horizontalLayout->removeWidget(ui->groupBox);
            auto* sidebar_scroll = new QScrollArea(this);
            sidebar_scroll->setObjectName(QStringLiteral("PerGameSidebarScroll"));
            sidebar_scroll->setWidgetResizable(true);
            sidebar_scroll->setFrameShape(QFrame::NoFrame);
            sidebar_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
            sidebar_scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
            sidebar_scroll->setSizeAdjustPolicy(QAbstractScrollArea::AdjustIgnored);
            sidebar_scroll->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
            sidebar_scroll->setMinimumWidth(290);
            sidebar_scroll->setMaximumWidth(340);
            ui->groupBox->setMinimumWidth(0);
            ui->groupBox->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
            sidebar_scroll->setWidget(ui->groupBox);
            ui->horizontalLayout->insertWidget(gb_idx, sidebar_scroll);
        }
    } else {
        ui->groupBox->setMinimumWidth(290);
        ui->groupBox->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    }
    ui->icon_view->setFixedSize(144, 144);
    ui->verticalLayout->setSpacing(8);
    ui->name_layout->setSpacing(3);
    ui->gridLayout_2->setVerticalSpacing(6);
    ui->gridLayout_2->setHorizontalSpacing(8);
    ui->filename_layout->setSpacing(3);

    QScreen* scr = (parentWidget() && parentWidget()->screen()) ? parentWidget()->screen()
                   : (screen() ? screen() : QGuiApplication::primaryScreen());
    if (scr) {
        const QRect avail = scr->availableGeometry();
        const int max_w = (std::max)(680, avail.width() - 48);
        const int max_h = (std::max)(420, avail.height() - 56);
        const int min_w = (std::min)(880, max_w);
        const int min_h = (std::min)(500, max_h);
        setMinimumSize(min_w, min_h);
        setMaximumSize(max_w, max_h);

        const int icon_dim = (avail.height() <= 800) ? 112 : 144;
        ui->icon_view->setFixedSize(icon_dim, icon_dim);

        int target_w = std::clamp(1120, min_w, max_w);
        int target_h = (std::min)(620, max_h);
        if (QWidget* main_win = parentWidget() ? parentWidget()->window() : nullptr) {
            if (main_win->isVisible() && !main_win->isMinimized()) {
                target_w = std::clamp(main_win->width() - 36, min_w, max_w);
                if (avail.height() <= 920) {
                    target_h = std::clamp((std::min)(main_win->height() - 16, avail.height() - 68),
                                          min_h, (std::min)(680, max_h));
                } else {
                    target_h = std::clamp(main_win->height() - 60, (std::min)(720, max_h), (std::min)(840, max_h));
                }
            }
        } else if (avail.height() <= 920) {
            target_h = std::clamp(avail.height() - 56, min_h, (std::min)(780, max_h));
        } else {
            target_h = std::clamp((avail.height() * 80) / 100, (std::min)(740, max_h), (std::min)(860, max_h));
        }
        resize(target_w, target_h);
    } else {
        setMinimumSize(880, 500);
        resize(1120, 680);
    }

    ui->display_name->setLineWrapMode(QTextEdit::WidgetWidth);
    ui->display_filename->setLineWrapMode(QTextEdit::WidgetWidth);
    ui->display_name->setAcceptRichText(false);
    ui->display_filename->setAcceptRichText(false);
    ui->display_filename->setMinimumHeight(78);
    ui->display_filename->setMaximumHeight(92);

    QFont bold_font = font();
    bold_font.setBold(true);
    ui->tabWidget->tabBar()->setFont(bold_font);
    ui->label->setFont(bold_font);
    ui->label_2->setFont(bold_font);
    ui->label_3->setFont(bold_font);
    ui->label_4->setFont(bold_font);
    ui->label_5->setFont(bold_font);
    ui->label_6->setFont(bold_font);
    ui->label_7->setFont(bold_font);

    addons_tab->SetTitleId(title_id);

    scene = new QGraphicsScene;
    ui->icon_view->setScene(scene);

    if (system.IsPoweredOn()) {
        QPushButton* apply_button = ui->buttonBox->addButton(QDialogButtonBox::Apply);
        connect(apply_button, &QAbstractButton::clicked, this,
                &ConfigurePerGame::HandleApplyButtonClicked);
    }

    QPushButton* reset_button = ui->buttonBox->addButton(QDialogButtonBox::RestoreDefaults);
    reset_button->setText(StormLang(
        QStringLiteral("↺ Сбросить настройки игры"),
        QStringLiteral("↺ Reset Per-Game Settings"),
        QStringLiteral("↺ Spieleinstellungen zurücksetzen"),
        QStringLiteral("↺ Réinitialiser les paramètres du jeu"),
        QStringLiteral("↺ 重置此游戏设置"),
        QStringLiteral("↺ ゲーム設定をリセット"),
        QStringLiteral("↺ استعادة إعدادات اللعبة"),
        QStringLiteral("↺ Restablecer ajustes del juego")));
    reset_button->setToolTip(StormLang(
        QStringLiteral("Сбросить все индивидуальные настройки этой игры и вернуть глобальные настройки эмулятора"),
        QStringLiteral("Reset all custom settings for this game and revert to global emulator settings")));
    connect(reset_button, &QAbstractButton::clicked, this, [this, specific_config, legacy_config, custom_path]() {
        QMessageBox ask_box(this);
        ask_box.setWindowTitle(StormLang(QStringLiteral("Сброс настроек игры"), QStringLiteral("Reset Per-Game Settings")));
        ask_box.setText(StormLang(
            QStringLiteral("<b>Вы уверены, что хотите сбросить все индивидуальные настройки этой игры?</b><br><br>Игра будет использовать стандартные глобальные настройки эмулятора."),
            QStringLiteral("<b>Are you sure you want to reset all custom settings for this game?</b><br><br>The game will revert to global emulator settings.")));
        ask_box.setIcon(QMessageBox::Question);
        auto* ok_btn = ask_box.addButton(StormLang(QStringLiteral("Сбросить"), QStringLiteral("Reset")), QMessageBox::AcceptRole);
        ask_box.addButton(StormLang(QStringLiteral("Отмена"), QStringLiteral("Cancel")), QMessageBox::RejectRole);
        ask_box.exec();
        if (ask_box.clickedButton() != ok_btn) {
            return;
        }
        std::error_code ec;
        std::filesystem::remove(custom_path / (specific_config + ".ini"), ec);
        std::filesystem::remove(custom_path / (legacy_config + ".ini"), ec);
        Settings::RestoreGlobalState(false);
        game_config = std::make_unique<QtConfig>(specific_config, Config::ConfigType::PerGameConfig);
        for (const auto tab : *tab_group) {
            tab->SetConfiguration();
        }
        ConfigurationShared::ReloadAllActiveWidgets();
        RefreshOverrideBadges();
        QMessageBox::information(
            this,
            StormLang(QStringLiteral("Сброс настроек"), QStringLiteral("Reset Settings"),
                      QStringLiteral("Einstellungen zurücksetzen"), QStringLiteral("Réinitialiser les paramètres"),
                      QStringLiteral("重置设置"), QStringLiteral("設定のリセット"),
                      QStringLiteral("إعادة ضبط الإعدادات"), QStringLiteral("Restablecer configuración")),
            StormLang(QStringLiteral("Персональные настройки игры сброшены на стандартные.\nИгра будет ориентироваться на глобальные настройки эмулятора."),
                      QStringLiteral("Per-game custom settings have been reset to defaults.\nThe game will now use the global emulator settings."),
                      QStringLiteral("Die spielspezifischen Einstellungen wurden zurückgesetzt.\nDas Spiel verwendet nun die globalen Emulator-Einstellungen."),
                      QStringLiteral("Les paramètres personnalisés du jeu ont été réinitialisés.\nLe jeu utilisera désormais les paramètres globaux de l'émulateur."),
                      QStringLiteral("游戏的自定义设置已恢复为默认值。\n游戏现在将使用模拟器的全局设置。"),
                      QStringLiteral("ゲーム個別の設定がデフォルトにリセットされました。\n今後はエミュレータの全体設定が使用されます。"),
                      QStringLiteral("تمت إعادة تعيين الإعدادات المخصصة للعبة إلى الوضع الافتراضي.\nستستخدم اللعبة الآن الإعدادات العامة للمحاكي."),
                      QStringLiteral("La configuración personalizada del juego se ha restablecido.\nEl juego usará ahora la configuración global del emulador.")));
    });

    if (const auto* fix_profile = Core::GameFixDatabase::GetProfileByTitleOrPath(title_id, file_name)) {
        QPushButton* autofix_button = ui->buttonBox->addButton(
            StormLang(QStringLiteral("Профиль авто-исправления"),
                      QStringLiteral("Auto-Fix Profile"),
                      QStringLiteral("Auto-Fix-Profil"),
                      QStringLiteral("Profil Auto-Fix"),
                      QStringLiteral("自动修复配置"),
                      QStringLiteral("自動修正プロファイル"),
                      QStringLiteral("ملف الإصلاح التلقائي"),
                      QStringLiteral("Perfil Auto-Fix")),
            QDialogButtonBox::ActionRole);
        autofix_button->setToolTip(QString::fromUtf8(fix_profile->fixes_ru.empty()
                                                         ? fix_profile->fixes_en.c_str()
                                                         : fix_profile->fixes_ru.c_str()));
        connect(autofix_button, &QAbstractButton::clicked, this, [this, file_name]() {
            Core::GameFixDatabase::ApplyProfileDirectly(title_id, file_name);
            for (const auto tab : *tab_group) {
                tab->SetConfiguration();
            }
            ConfigurationShared::ReloadAllActiveWidgets();
            QMessageBox::information(
                this,
                StormLang(QStringLiteral("Профиль авто-исправления применён"),
                          QStringLiteral("Auto-Fix Profile Applied"),
                          QStringLiteral("Auto-Fix-Profil angewendet"),
                          QStringLiteral("Profil Auto-Fix appliqué"),
                          QStringLiteral("已应用自动修复配置"),
                          QStringLiteral("自動修正プロファイルを適用しました"),
                          QStringLiteral("تم تطبيق ملف الإصلاح التلقائي"),
                          QStringLiteral("Perfil Auto-Fix aplicado")),
                StormLang(QStringLiteral("Рекомендуемые настройки STORM GameFix для этой игры загружены в форму.\nНажмите «ОК» или «Применить», чтобы сохранить их."),
                          QStringLiteral("Recommended STORM GameFix settings for this game have been loaded.\nClick OK or Apply to save them."),
                          QStringLiteral("Die empfohlenen STORM GameFix-Einstellungen wurden geladen.\nKlicken Sie auf OK oder Anwenden, um sie zu speichern."),
                          QStringLiteral("Les paramètres recommandés STORM GameFix ont été chargés.\nCliquez sur OK ou Appliquer pour enregistrer."),
                          QStringLiteral("已加载推荐的 STORM GameFix 游戏配置。\n点击“确定”或“应用”以保存。"),
                          QStringLiteral("推奨される STORM GameFix 設定が読み込まれました。\nOK または適用をクリックして保存してください。"),
                          QStringLiteral("تم تحميل إعدادات STORM GameFix الموصى بها لهذه اللعبة.\nاضغط على موافق أو تطبيق للحفظ."),
                          QStringLiteral("Se han cargado los ajustes recomendados de STORM GameFix.\nHaga clic en Aceptar o Aplicar para guardarlos.")));
        });
    }

    if (auto* cancel_btn = ui->buttonBox->button(QDialogButtonBox::Cancel)) {
        cancel_btn->setProperty("isCancelButton", true);
        cancel_btn->setText(StormCancelText());
        cancel_btn->setCursor(Qt::PointingHandCursor);
    }

    FinalizeLazyTab(addons_tab.get());
    StormUI::StructureEngine::ModernizeForm(this);
    StormUI::StructureEngine::InstallEscDismiss(this);

    const StormTheme::Palette pal = StormTheme::GetThemePalette();
    setStyleSheet(StormDesign::BuildConfigDialogStylesheet(pal, true));

    RetranslateUI();
    LoadConfiguration();

    SetupConflictBanner();
    CheckConflicts();
    setUpdatesEnabled(true);
}

void ConfigurePerGame::FinalizeLazyTab(QWidget* tab) {
    if (!tab) return;
    for (auto* sa : tab->findChildren<QScrollArea*>()) {
        sa->setWidgetResizable(true);
        sa->setFrameShape(QFrame::NoFrame);
        sa->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        sa->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        sa->setSizeAdjustPolicy(QAbstractScrollArea::AdjustIgnored);
        sa->setMinimumSize(200, 160);
    }
    StormUI::StructureEngine::ModernizeForm(tab);
    for (auto* gb : tab->findChildren<QGroupBox*>()) {
        if (!gb->title().isEmpty()) {
            QFont f = gb->font();
            f.setBold(true);
            const QFontMetrics fm(f);
            const int extra = gb->isCheckable() ? 58 : 38;
            const int needed = fm.horizontalAdvance(gb->title()) + extra;
            if (gb->minimumWidth() < needed) {
                gb->setMinimumWidth(needed);
            }
        }
    }
}

void ConfigurePerGame::EnsureGeneralSubTabConstructed(int tab_index) {
    if (!m_general_tabs || tab_index <= 0) {
        return;
    }
    QWidget* cur_w = m_general_tabs->widget(tab_index);
    QWidget* new_w = nullptr;
    if (tab_index == 1 && !gamebanana_tab) {
        gamebanana_tab = std::make_unique<ConfigureGameBananaMods>(
            system, title_id, QString::fromStdString(m_file_name), addons_tab.get(), this);
        if (!m_title_text.isEmpty()) {
            gamebanana_tab->SetGameInfo(title_id, m_title_text);
        }
        connect(gamebanana_tab.get(), &ConfigureGameBananaMods::ModInstalled, this, [this]() {
            if (file && addons_tab) {
                addons_tab->LoadFromFile(file);
            }
        });
        new_w = gamebanana_tab.get();
    } else if (tab_index == 2 && !amiibo_tab) {
        amiibo_tab = std::make_unique<ConfigurePerGameAmiibo>(
            system, title_id, QString::fromStdString(m_file_name), this);
        if (!m_title_text.isEmpty()) {
            amiibo_tab->SetGameInfo(title_id, m_title_text);
        }
        new_w = amiibo_tab.get();
    } else if (tab_index == 3 && !cheats_tab) {
        cheats_tab = std::make_unique<ConfigurePerGameCheats>(
            system, title_id, QString::fromStdString(m_file_name), this);
        new_w = cheats_tab.get();
    } else if (tab_index == 4 && !applets_tab) {
        applets_tab = std::make_unique<ConfigureApplets>(system, tab_group, *builder, this);
        new_w = applets_tab.get();
    }

    if (new_w && cur_w && cur_w != new_w) {
        const bool was_enabled = updatesEnabled();
        if (was_enabled) setUpdatesEnabled(false);
        [[maybe_unused]] const QSignalBlocker blocker(m_general_tabs);
        const QString title = m_general_tabs->tabText(tab_index);
        const QIcon icon = m_general_tabs->tabIcon(tab_index);
        m_general_tabs->removeTab(tab_index);
        cur_w->deleteLater();
        m_general_tabs->insertTab(tab_index, new_w, icon, title);
        m_general_tabs->setCurrentIndex(tab_index);
        FinalizeLazyTab(new_w);
        RefreshOverrideBadges();
        if (was_enabled) setUpdatesEnabled(true);
    }
}

void ConfigurePerGame::EnsureCategoryConstructed(int category_index) {
    const bool was_enabled = updatesEnabled();
    if (was_enabled) setUpdatesEnabled(false);
    switch (category_index) {
    case 0:
        break;
    case 1:
        if (!system_tab && m_system_tabs) {
            system_tab = std::make_unique<ConfigureSystem>(system, tab_group, *builder, this);
            cpu_tab = std::make_unique<ConfigureCpu>(system, tab_group, *builder, this);
            FinalizeLazyTab(system_tab.get());
            FinalizeLazyTab(cpu_tab.get());
            m_system_tabs->addTab(system_tab.get(), StormIcons::Get(StormIcons::IconId::CatSystem, 18), tr("System"));
            m_system_tabs->addTab(cpu_tab.get(), StormIcons::Get(StormIcons::IconId::CatCpu, 18), tr("CPU"));
        }
        break;
    case 2:
        if (!graphics_tab && m_graphics_tabs) {
            graphics_advanced_tab =
                std::make_unique<ConfigureGraphicsAdvanced>(system, tab_group, *builder, this);
            graphics_extensions_tab =
                std::make_unique<ConfigureGraphicsExtensions>(system, tab_group, *builder, this);
            graphics_tab = std::make_unique<ConfigureGraphics>(
                system, m_vk_records,
                [this]() {
                    if (graphics_advanced_tab) {
                        graphics_advanced_tab->ExposeComputeOption();
                    }
                },
                [](Settings::AspectRatio, Settings::ResolutionSetup) {}, tab_group, *builder, this);
            FinalizeLazyTab(graphics_tab.get());
            FinalizeLazyTab(graphics_advanced_tab.get());
            FinalizeLazyTab(graphics_extensions_tab.get());
            m_graphics_tabs->addTab(graphics_tab.get(), StormIcons::Get(StormIcons::IconId::CatGraphics, 18), tr("Graphics"));
            m_graphics_tabs->addTab(graphics_advanced_tab.get(), StormIcons::Get(StormIcons::IconId::TabAdvanced, 18),
                                    StormLang(QStringLiteral("Расширенная графика"), QStringLiteral("Advanced Graphics"), QStringLiteral("Erweiterte Grafik"), QStringLiteral("Graphismes avancés"), QStringLiteral("高级图形"), QStringLiteral("拡張描画")));
            m_graphics_tabs->addTab(graphics_extensions_tab.get(), StormIcons::Get(StormIcons::IconId::TabShaders, 18),
                                    StormLang(QStringLiteral("Дополнительная графика"), QStringLiteral("Extended Graphics"), QStringLiteral("Zusätzliche Grafik"), QStringLiteral("Graphismes étendus"), QStringLiteral("扩展图形"), QStringLiteral("追加描画")));
        }
        break;
    case 3:
        if (!audio_tab && m_audio_tabs) {
            audio_tab = std::make_unique<ConfigureAudio>(system, tab_group, *builder, this);
            FinalizeLazyTab(audio_tab.get());
            m_audio_tabs->addTab(audio_tab.get(), StormIcons::Get(StormIcons::IconId::CatAudio, 18), tr("Audio"));
        }
        break;
    case 4:
        if (!input_tab && m_input_tabs) {
            input_tab = std::make_unique<ConfigureInputPerGame>(system, game_config.get(), this);
            FinalizeLazyTab(input_tab.get());
            m_input_tabs->addTab(input_tab.get(), StormIcons::Get(StormIcons::IconId::CatControls, 18),
                                 StormLang(QStringLiteral("Управление"), QStringLiteral("Controls"), QStringLiteral("Steuerung"), QStringLiteral("Commandes"), QStringLiteral("控制"), QStringLiteral("操作"), QStringLiteral("التحكم"), QStringLiteral("Controles")));
        }
        break;
    case 5:
        if (!network_tab && m_network_tabs) {
            network_tab = std::make_unique<ConfigureNetwork>(system, this);
            FinalizeLazyTab(network_tab.get());
            m_network_tabs->addTab(network_tab.get(), StormIcons::Get(StormIcons::IconId::SecNetwork, 18),
                                   StormLang(QStringLiteral("Сеть"), QStringLiteral("Network"), QStringLiteral("Netzwerk"), QStringLiteral("Réseau"), QStringLiteral("网络"), QStringLiteral("ネットワーク"), QStringLiteral("الشبكة"), QStringLiteral("Red")));
        }
        break;
    default:
        break;
    }
    RefreshOverrideBadges();
    if (was_enabled) setUpdatesEnabled(true);
}

void ConfigurePerGame::EnsureAllConstructed() {
    for (int sub = 1; sub <= 4; ++sub) {
        EnsureGeneralSubTabConstructed(sub);
    }
    for (int cat = 1; cat <= 5; ++cat) {
        EnsureCategoryConstructed(cat);
    }
}

ConfigurePerGame::~ConfigurePerGame() {
    ConfigurationShared::SetCurrentPerGameTitleId(0);
}

void ConfigurePerGame::ApplyConfiguration() {
    for (const auto tab : *tab_group) {
        if (tab) tab->ApplyConfiguration();
    }
    if (addons_tab) addons_tab->ApplyConfiguration();
    if (cheats_tab) cheats_tab->ApplyConfiguration();
    if (input_tab) input_tab->ApplyConfiguration();
    if (network_tab) network_tab->ApplyConfiguration();
    if (applets_tab) applets_tab->ApplyConfiguration();

    if (Settings::IsDockedMode() && Settings::values.players.GetValue()[0].controller_type ==
                                        Settings::ControllerType::Handheld) {
        Settings::values.use_docked_mode.SetValue(Settings::ConsoleMode::Handheld);
        Settings::values.use_docked_mode.SetGlobal(true);
    }

    system.ApplySettings();
    Settings::LogSettings();

    game_config->SaveAllValues();
}

void ConfigurePerGame::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) {
        RetranslateUI();
    }

    QDialog::changeEvent(event);
}

void ConfigurePerGame::showEvent(QShowEvent* event) {
    QDialog::showEvent(event);
    if (ui && ui->display_developer) {
        ui->display_developer->setCursorPosition(0);
        ui->display_developer->home(false);
    }
}

void ConfigurePerGame::RetranslateUI() {
    ui->retranslateUi(this);
    if (m_search_edit) {
        m_search_edit->setPlaceholderText(StormLang(
            QStringLiteral("Быстрый поиск настройки в свойствах игры (например: 21:9, 60 FPS, LSFG, Vulkan, память)..."),
            QStringLiteral("Quick search per-game settings (e.g. 21:9, 60 FPS, LSFG, Vulkan, memory)..."),
            QStringLiteral("Spiel-Einstellungen schnell suchen (z. B. 21:9, 60 FPS, LSFG, Vulkan, Speicher)..."),
            QStringLiteral("Recherche rapide des paramètres du jeu (ex. 21:9, 60 FPS, LSFG, Vulkan, mémoire)..."),
            QStringLiteral("快速搜索此游戏设置（例如：21:9、60 FPS、LSFG、Vulkan、内存）..."),
            QStringLiteral("ゲーム別設定をクイック検索（例：21:9、60 FPS、LSFG、Vulkan、メモリ）..."),
            QStringLiteral("بحث سريع في إعدادات اللعبة (مثل: 21:9، 60 FPS، LSFG، Vulkan، الذاكرة)..."),
            QStringLiteral("Búsqueda rápida de ajustes del juego (ej.: 21:9, 60 FPS, LSFG, Vulkan, memoria)...")));
    }
    ui->label->setText(StormLang(QStringLiteral("Название"), QStringLiteral("Title")));
    ui->label_2->setText(StormLang(QStringLiteral("Разработчик:"), QStringLiteral("Developer:")));
    ui->label_3->setText(StormLang(QStringLiteral("Версия:"), QStringLiteral("Version:")));
    ui->label_4->setText(StormLang(QStringLiteral("ID приложения:"), QStringLiteral("Program ID:")));
    ui->label_5->setText(StormLang(QStringLiteral("Формат:"), QStringLiteral("Format:")));
    ui->label_6->setText(StormLang(QStringLiteral("Размер:"), QStringLiteral("Size:")));
    ui->label_7->setText(StormLang(QStringLiteral("Имя файла"), QStringLiteral("File Name")));

    if (m_general_tabs) {
        m_general_tabs->setTabText(0, tr("Add-Ons"));
        m_general_tabs->setTabText(1, StormLang(QStringLiteral("Моды GameBanana"), QStringLiteral("GameBanana Mods"), QStringLiteral("GameBanana-Mods"), QStringLiteral("Mods GameBanana"), QStringLiteral("GameBanana 模组"), QStringLiteral("GameBanana Mod"), QStringLiteral("تعديلات GameBanana"), QStringLiteral("Mods de GameBanana")));
        m_general_tabs->setTabText(2, tr("Amiibo"));
        m_general_tabs->setTabText(3, StormLang(QStringLiteral("Читы"), QStringLiteral("Cheats"), QStringLiteral("Cheats"), QStringLiteral("Triche"), QStringLiteral("作弊码"), QStringLiteral("チート"), QStringLiteral("الغش"), QStringLiteral("Trucos")));
        m_general_tabs->setTabText(4, StormLang(QStringLiteral("Апплеты"), QStringLiteral("Applets"), QStringLiteral("Applets"), QStringLiteral("Applets"), QStringLiteral("小程序"), QStringLiteral("アプレット"), QStringLiteral("البريمجات"), QStringLiteral("Applets")));
    }
    if (m_system_tabs && m_system_tabs->count() >= 2) {
        m_system_tabs->setTabText(0, tr("System"));
        m_system_tabs->setTabText(1, tr("CPU"));
    }
    if (m_graphics_tabs && m_graphics_tabs->count() >= 3) {
        m_graphics_tabs->setTabText(0, tr("Graphics"));
        m_graphics_tabs->setTabText(1, StormLang(QStringLiteral("Расширенная графика"), QStringLiteral("Advanced Graphics"), QStringLiteral("Erweiterte Grafik"), QStringLiteral("Graphismes avancés"), QStringLiteral("高级图形"), QStringLiteral("拡張描画")));
        m_graphics_tabs->setTabText(2, StormLang(QStringLiteral("Дополнительная графика"), QStringLiteral("Extended Graphics"), QStringLiteral("Zusätzliche Grafik"), QStringLiteral("Graphismes étendus"), QStringLiteral("扩展图形"), QStringLiteral("追加描画")));
    }
    if (m_audio_tabs && m_audio_tabs->count() >= 1) {
        m_audio_tabs->setTabText(0, tr("Audio"));
    }
    if (m_input_tabs && m_input_tabs->count() >= 1) {
        m_input_tabs->setTabText(0, StormLang(QStringLiteral("Управление"), QStringLiteral("Controls"), QStringLiteral("Steuerung"), QStringLiteral("Commandes"), QStringLiteral("控制"), QStringLiteral("操作"), QStringLiteral("التحكم"), QStringLiteral("Controles")));
    }
    if (m_network_tabs && m_network_tabs->count() >= 1) {
        m_network_tabs->setTabText(0, StormLang(QStringLiteral("Сеть"), QStringLiteral("Network"), QStringLiteral("Netzwerk"), QStringLiteral("Réseau"), QStringLiteral("网络"), QStringLiteral("ネットワーク"), QStringLiteral("الشبكة"), QStringLiteral("Red")));
    }

    for (auto* gb : findChildren<QGroupBox*>()) {
        if (!gb->title().isEmpty()) {
            QFont f = gb->font();
            f.setBold(true);
            const QFontMetrics fm(f);
            const int extra = gb->isCheckable() ? 58 : 38;
            const int needed = fm.horizontalAdvance(gb->title()) + extra;
            if (gb->minimumWidth() < needed) {
                gb->setMinimumWidth(needed);
            }
        }
    }
}

void ConfigurePerGame::HandleApplyButtonClicked() {
    UISettings::values.configuration_applied = true;
    ApplyConfiguration();
}

void ConfigurePerGame::OnSearchTextChanged(const QString& text) {
    if (text.trimmed().isEmpty()) {
        if (m_search_debounce_timer) {
            m_search_debounce_timer->stop();
        }
        RunSearchFilter();
    } else if (m_search_debounce_timer) {
        m_search_debounce_timer->start();
    } else {
        RunSearchFilter();
    }
}

void ConfigurePerGame::RunSearchFilter() {
    const QString query = m_search_edit ? m_search_edit->text().trimmed() : QString{};
    const bool has_query = !query.isEmpty();

    const bool was_enabled = updatesEnabled();
    if (was_enabled) setUpdatesEnabled(false);

    if (has_query) {
        EnsureAllConstructed();
    }

    const std::vector<QWidget*> all_tabs = {
        addons_tab.get(),
        gamebanana_tab.get(),
        amiibo_tab.get(),
        cheats_tab.get(),
        applets_tab.get(),
        system_tab.get(),
        cpu_tab.get(),
        graphics_tab.get(),
        graphics_advanced_tab.get(),
        graphics_extensions_tab.get(),
        audio_tab.get(),
        input_tab.get(),
        network_tab.get()
    };

    const std::vector<QTabWidget*> all_tw = {
        m_general_tabs, m_system_tabs, m_graphics_tabs,
        m_audio_tabs, m_input_tabs, m_network_tabs
    };

    if (!has_query) {
        RefreshOverrideBadges();
        for (QWidget* tab : all_tabs) {
            if (!tab) continue;
            for (auto* w : tab->findChildren<QWidget*>()) {
                if (w->property("_storm_search_hidden").toBool()) {
                    w->setProperty("_storm_search_hidden", false);
                    w->setVisible(true);
                }
            }
        }
        for (auto* tw : all_tw) {
            if (!tw) continue;
            for (int idx = 0; idx < tw->count(); ++idx) {
                QString title = tw->tabText(idx);
                static const QRegularExpression badge_re(QStringLiteral(R"(\s*\(\d+\))"));
                title.remove(badge_re);
                tw->setTabText(idx, title);
            }
        }
        if (graphics_tab) {
            graphics_tab->SetConfiguration();
        }
        if (was_enabled) setUpdatesEnabled(true);
        return;
    }

    auto widget_matches = [&](QWidget* w) -> bool {
        if (w->toolTip().contains(query, Qt::CaseInsensitive)) {
            return true;
        }
        for (const auto* lbl : w->findChildren<QLabel*>()) {
            if (lbl->text().contains(query, Qt::CaseInsensitive) ||
                lbl->toolTip().contains(query, Qt::CaseInsensitive)) {
                return true;
            }
        }
        for (const auto* cb : w->findChildren<QCheckBox*>()) {
            if (cb->text().contains(query, Qt::CaseInsensitive) ||
                cb->toolTip().contains(query, Qt::CaseInsensitive)) {
                return true;
            }
        }
        for (const auto* combo : w->findChildren<QComboBox*>()) {
            for (int i = 0; i < combo->count(); ++i) {
                if (combo->itemText(i).contains(query, Qt::CaseInsensitive)) {
                    return true;
                }
            }
        }
        return false;
    };

    QWidget* first_matching_tab = nullptr;
    for (QWidget* tab : all_tabs) {
        if (!tab) continue;
        int tab_matches = 0;
        const auto shared_widgets = tab->findChildren<ConfigurationShared::Widget*>();
        if (!shared_widgets.isEmpty()) {
            for (auto* sw : shared_widgets) {
                const bool match = widget_matches(sw);
                if (!match) {
                    if (sw->isVisible() || sw->property("_storm_search_hidden").toBool()) {
                        sw->setProperty("_storm_search_hidden", true);
                        sw->setVisible(false);
                    }
                } else {
                    if (sw->property("_storm_search_hidden").toBool()) {
                        sw->setProperty("_storm_search_hidden", false);
                        sw->setVisible(true);
                    }
                    tab_matches++;
                }
            }
        } else {
            const auto group_boxes = tab->findChildren<QGroupBox*>();
            for (auto* gb : group_boxes) {
                const bool match = widget_matches(gb);
                if (!match) {
                    if (gb->isVisible() || gb->property("_storm_search_hidden").toBool()) {
                        gb->setProperty("_storm_search_hidden", true);
                        gb->setVisible(false);
                    }
                } else {
                    if (gb->property("_storm_search_hidden").toBool()) {
                        gb->setProperty("_storm_search_hidden", false);
                        gb->setVisible(true);
                    }
                    tab_matches++;
                }
            }
        }

        for (auto* tw : all_tw) {
            if (!tw) continue;
            int idx = tw->indexOf(tab);
            if (idx >= 0) {
                QString title = tw->tabText(idx);
                static const QRegularExpression badge_re(QStringLiteral(R"(\s*\(\d+\))"));
                title.remove(badge_re);
                if (tab_matches > 0) {
                    tw->setTabText(idx, QStringLiteral("%1 (%2)").arg(title).arg(tab_matches));
                    if (!first_matching_tab) {
                        first_matching_tab = tab;
                    }
                } else {
                    tw->setTabText(idx, title);
                }
                break;
            }
        }
    }

    if (first_matching_tab && m_category_stack) {
        for (int cat_idx = 0; cat_idx < m_category_stack->count(); ++cat_idx) {
            auto* tw = qobject_cast<QTabWidget*>(m_category_stack->widget(cat_idx));
            if (!tw) continue;
            int t_idx = tw->indexOf(first_matching_tab);
            if (t_idx >= 0) {
                m_selector_list->setCurrentRow(cat_idx);
                tw->setCurrentIndex(t_idx);
                break;
            }
        }
    }
    if (was_enabled) setUpdatesEnabled(true);
}

void ConfigurePerGame::LoadFromFile(FileSys::VirtualFile file_) {
    file = std::move(file_);
    LoadConfiguration();
}

void ConfigurePerGame::LoadConfiguration() {
    if (file == nullptr) {
        return;
    }

    ui->display_title_id->setText(
        QStringLiteral("%1").arg(title_id, 16, 16, QLatin1Char{'0'}).toUpper());
    ui->display_title_id->setCursorPosition(0);
    ui->display_title_id->home(false);

    const FileSys::PatchManager pm{title_id, system.GetFileSystemController(),
                                   system.GetContentProvider()};
    const auto control = pm.GetControlMetadata();
    const auto loader = Loader::GetLoader(system, file);

    QString title_text;
    QString dev_text;
    QString ver_str;

    FileSys::NACP file_nacp;
    if (loader != nullptr && loader->ReadControlData(file_nacp) == Loader::ResultStatus::Success) {
        title_text = QString::fromStdString(file_nacp.GetApplicationName());
        dev_text = QString::fromStdString(file_nacp.GetDeveloperName());
        const auto nacp_ver = file_nacp.GetVersionString();
        if (!nacp_ver.empty() && nacp_ver != "0") {
            ver_str = QString::fromStdString(nacp_ver);
        }
    }

    if (title_text.trimmed().isEmpty() && loader != nullptr) {
        std::string title;
        if (loader->ReadTitle(title) == Loader::ResultStatus::Success) {
            title_text = QString::fromStdString(title);
        }
    }

    if (title_text.trimmed().isEmpty()) {
        title_text = QString::fromStdString(file->GetName());
    }

    while (ver_str.startsWith(QLatin1Char('v'), Qt::CaseInsensitive)) {
        ver_str.remove(0, 1);
    }
    ver_str = ver_str.trimmed();

    u64 internal_ver = 0;
    // If NACP returned a raw numeric internal version (e.g. "458752" without dots), treat it as internal_ver
    if (!ver_str.isEmpty() && !ver_str.contains(QLatin1Char('.'))) {
        bool ok_num = false;
        const u64 raw_num = ver_str.toULongLong(&ok_num);
        if (ok_num && raw_num > 0) {
            internal_ver = raw_num;
        }
        ver_str.clear();
    }

    // Extract paired version (e.g. "(1.5.1 - 262144 - ...)") from filename if present
    static const QRegularExpression fn_pair_ver_regex{QStringLiteral(R"(\(([0-9]+\.[0-9]+(?:\.[0-9]+)*)\s*-\s*([0-9]+))")};
    const auto fm = fn_pair_ver_regex.match(QString::fromStdString(file->GetName()));
    if (fm.hasMatch() && !fm.captured(1).isEmpty()) {
        if (!fm.captured(2).isEmpty()) {
            const u64 f_int = fm.captured(2).toULongLong();
            if (f_int > 0) {
                internal_ver = f_int;
            }
        }
        if (fm.captured(1) != QStringLiteral("1.0.0") || ver_str.isEmpty() || ver_str == QStringLiteral("0")) {
            ver_str = fm.captured(1);
        }
    } else {
        static const QRegularExpression fn_ver_regex{QStringLiteral(R"((?:[\(\[\s]v?|\b)([0-9]+\.[0-9]+(?:\.[0-9]+)*)(?!\s*(?:GB|MB|KB|TB|ГБ|МБ|КБ|Б|B)\b))")};
        const auto m = fn_ver_regex.match(QString::fromStdString(file->GetName()));
        if (m.hasMatch() && m.hasCaptured(1)) {
            const QString parsed_ver = m.captured(1);
            if (!parsed_ver.isEmpty() && (ver_str.isEmpty() || ver_str == QStringLiteral("1.0.0"))) {
                ver_str = parsed_ver;
            }
        }
    }

    if (internal_ver == 0) {
        static const QRegularExpression fn_vnum_regex{QStringLiteral(R"(\[v([0-9]+)\])")};
        const auto vm = fn_vnum_regex.match(QString::fromStdString(file->GetName()));
        if (vm.hasMatch()) {
            internal_ver = vm.captured(1).toULongLong();
        }
    }

    // Convert Switch 65536-step internal version (e.g. 458752 -> 1.0.7) when display version is missing or placeholder 1.0.0
    if ((ver_str.isEmpty() || ver_str == QStringLiteral("0") || ver_str == QStringLiteral("1.0.0") || ver_str == QStringLiteral("1.0")) &&
        internal_ver > 0 && (internal_ver % 65536ULL) == 0 && (internal_ver / 65536ULL) <= 200) {
        ver_str = QStringLiteral("1.0.%1").arg(internal_ver / 65536ULL);
    }

    while (ver_str.startsWith(QLatin1Char('v'), Qt::CaseInsensitive)) {
        ver_str.remove(0, 1);
    }
    ver_str = ver_str.trimmed();

    if (ver_str.isEmpty() || ver_str == QStringLiteral("0")) {
        ver_str = QStringLiteral("1.0.0");
    }

    QString full_ver_text = ver_str;
    if (internal_ver > 0 && full_ver_text != QString::number(internal_ver)) {
        full_ver_text.append(QStringLiteral(" (%1)").arg(internal_ver));
    }

    addons_tab->SetGameVersion(full_ver_text);
    addons_tab->LoadFromFile(file);

    ui->display_name->setPlainText(title_text);
    ui->display_developer->setText(dev_text);
    ui->display_developer->setCursorPosition(0);
    ui->display_developer->home(false);
    ui->display_developer->setToolTip(dev_text);

    ui->display_version->setText(full_ver_text);
    ui->display_version->setCursorPosition(0);
    ui->display_version->home(false);

    m_title_text = title_text;
    if (gamebanana_tab) {
        gamebanana_tab->SetGameInfo(title_id, title_text);
    }
    if (amiibo_tab) {
        amiibo_tab->SetGameInfo(title_id, title_text);
    }

    ui->icon_view->setFrameShape(QFrame::NoFrame);
    ui->icon_view->setStyleSheet(QStringLiteral("background: transparent; border: none;"));

    QPixmap map;
    if (control.second != nullptr) {
        const auto bytes = control.second->ReadAllBytes();
        map.loadFromData(bytes.data(), static_cast<u32>(bytes.size()));
    }
    if (map.isNull() && loader != nullptr) {
        std::vector<u8> bytes;
        if (loader->ReadIcon(bytes) == Loader::ResultStatus::Success) {
            map.loadFromData(bytes.data(), static_cast<u32>(bytes.size()));
        }
    }
    if (map.isNull()) {
        const auto cache_dir = Common::FS::GetEdenPath(Common::FS::EdenPath::CacheDir) / "game_list";
        const auto icon_file = cache_dir / "icons" / fmt::format("{:016X}.png", title_id);
        const auto jpeg_file = cache_dir / fmt::format("{:016X}.jpeg", title_id);
        const QString icon_str = QString::fromStdString(Common::FS::PathToUTF8String(icon_file));
        const QString jpeg_str = QString::fromStdString(Common::FS::PathToUTF8String(jpeg_file));
        if (QFile::exists(icon_str)) {
            map.load(icon_str);
        } else if (QFile::exists(jpeg_str)) {
            map.load(jpeg_str);
        }
    }

    scene->clear();
    const int icon_dim = (ui->icon_view->width() > 0) ? ui->icon_view->width() : 144;
    scene->setSceneRect(0, 0, icon_dim, icon_dim);
    ui->icon_view->setSceneRect(0, 0, icon_dim, icon_dim);

    if (!map.isNull()) {
        const qreal dpr = devicePixelRatioF();
        const int px_dim = static_cast<int>(std::round(icon_dim * dpr));
        QPixmap rounded(px_dim, px_dim);
        rounded.fill(Qt::transparent);
        {
            QPainter painter(&rounded);
            painter.setRenderHint(QPainter::Antialiasing);
            painter.setRenderHint(QPainter::SmoothPixmapTransform);
            QPainterPath rpath;
            rpath.addRoundedRect(0, 0, px_dim, px_dim, static_cast<int>(12 * dpr), static_cast<int>(12 * dpr));
            painter.setClipPath(rpath);
            painter.drawPixmap(0, 0, px_dim, px_dim, map.scaled(px_dim, px_dim, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation));
        }
        rounded.setDevicePixelRatio(dpr);
        scene->addPixmap(rounded);
    }

    ui->display_filename->setPlainText(QString::fromStdString(file->GetName()));

    QString format_str = QString::fromStdString(Loader::GetFileTypeString(loader ? loader->GetFileType() : Loader::FileType::Unknown));
    const auto ext = Common::ToLower(std::string(Common::FS::GetExtensionFromFilename(file->GetName())));
    if (ext == "nsz") {
        format_str = QStringLiteral("NSZ");
    } else if (ext == "xcz") {
        format_str = QStringLiteral("XCZ");
    }
    ui->display_format->setText(format_str);
    ui->display_format->setCursorPosition(0);
    ui->display_format->home(false);

    const auto valueText = StormFormat::ReadableByteSize(static_cast<qulonglong>(file->GetSize()));
    ui->display_size->setText(valueText);
    ui->display_size->setCursorPosition(0);
    ui->display_size->home(false);

    PlayTime::PlayTimeManager ptm;
    const u64 pt_sec = ptm.GetPlayTime(title_id);
    const QString play_time_str = QString::fromStdString(PlayTime::PlayTimeManager::GetReadablePlayTime(pt_sec));
    if (!play_time_str.isEmpty() && ui->display_size) {
        ui->display_size->setToolTip(StormLang(
            QStringLiteral("Размер: %1 • Общее время в игре: %2").arg(valueText, play_time_str),
            QStringLiteral("Size: %1 • Total Playtime: %2").arg(valueText, play_time_str)
        ));
    }

    RefreshOverrideBadges();
}

void ConfigurePerGame::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Escape) {
        reject();
        return;
    }
    QDialog::keyPressEvent(event);
}

void ConfigurePerGame::RefreshOverrideBadges() {
    const std::vector<QTabWidget*> all_tw = {
        m_general_tabs, m_system_tabs, m_graphics_tabs,
        m_audio_tabs, m_input_tabs, m_network_tabs
    };
    for (auto* tw : all_tw) {
        if (!tw) continue;
        for (int t = 0; t < tw->count(); ++t) {
            QWidget* tab = tw->widget(t);
            if (!tab) continue;
            int overrides = 0;
            const auto shared_widgets = tab->findChildren<ConfigurationShared::Widget*>();
            for (const auto* sw : shared_widgets) {
                if (sw && sw->restore_button && sw->restore_button->isEnabled()) {
                    overrides++;
                }
            }
            QString title = tw->tabText(t);
            static const QRegularExpression badge_re(QStringLiteral(R"(\s*\[•\s*\d+\]|\s*\(\d+\))"));
            title.remove(badge_re);
            if (overrides > 0) {
                tw->setTabText(t, QStringLiteral("%1 [• %2]").arg(title).arg(overrides));
            } else {
                tw->setTabText(t, title);
            }
        }
    }
}

void ConfigurePerGame::PopulateSelectionList() {
    struct SidebarCategory {
        QString label;
        StormIcons::IconId icon_id;
        QList<QWidget*> tabs;
    };
    const std::array<SidebarCategory, 6> items{{
        {StormLang(QStringLiteral("Общие"), QStringLiteral("General"), QStringLiteral("Allgemein"), QStringLiteral("Général"), QStringLiteral("通用"), QStringLiteral("全般")),
         StormIcons::IconId::CatGeneral,
         {addons_tab.get(), gamebanana_tab.get(), amiibo_tab.get(), cheats_tab.get(), applets_tab.get()}},
        {StormLang(QStringLiteral("Система"), QStringLiteral("System"), QStringLiteral("System"), QStringLiteral("Système"), QStringLiteral("系统"), QStringLiteral("システム")),
         StormIcons::IconId::CatSystem,
         {system_tab.get(), cpu_tab.get()}},
        {StormLang(QStringLiteral("Графика"), QStringLiteral("Graphics"), QStringLiteral("Grafik"), QStringLiteral("Graphismes"), QStringLiteral("图形"), QStringLiteral("グラフィックス")),
         StormIcons::IconId::CatGraphics,
         {graphics_tab.get(), graphics_advanced_tab.get(), graphics_extensions_tab.get()}},
        {StormLang(QStringLiteral("Звук"), QStringLiteral("Audio"), QStringLiteral("Audio"), QStringLiteral("Audio"), QStringLiteral("音频"), QStringLiteral("オーディオ")),
         StormIcons::IconId::CatAudio,
         {audio_tab.get()}},
        {StormLang(QStringLiteral("Управление"), QStringLiteral("Controls"), QStringLiteral("Steuerung"), QStringLiteral("Commandes"), QStringLiteral("控制"), QStringLiteral("操作")),
         StormIcons::IconId::CatControls,
         {input_tab.get()}},
        {StormLang(QStringLiteral("Сеть"), QStringLiteral("Network"), QStringLiteral("Netzwerk"), QStringLiteral("Réseau"), QStringLiteral("网络"), QStringLiteral("ネットワーク")),
         StormIcons::IconId::SecNetwork,
         {network_tab.get()}},
    }};

    if (!m_selector_list) return;

    QFont list_font = m_selector_list->font();
    list_font.setBold(true);
    m_selector_list->setFont(list_font);
    m_selector_list->setIconSize(QSize(18, 18));

    [[maybe_unused]] const QSignalBlocker blocker(m_selector_list);
    m_selector_list->clear();
    const QFontMetrics fm(list_font);
    int max_item_w = 220;
    for (const auto& entry : items) {
        auto* const item = new QListWidgetItem(StormIcons::Get(entry.icon_id, 18), entry.label);
        item->setFont(list_font);
        item->setData(Qt::UserRole, QVariant::fromValue(entry.tabs));
        max_item_w = std::max(max_item_w, fm.horizontalAdvance(entry.label) + 72);
        m_selector_list->addItem(item);
    }
    m_selector_list->setFixedWidth(max_item_w);
}

void ConfigurePerGame::UpdateVisibleTabs() {
    if (!m_selector_list || !m_category_stack) {
        return;
    }
    const int row = m_selector_list->currentRow();
    if (row >= 0 && row < m_category_stack->count()) {
        EnsureCategoryConstructed(row);
        m_category_stack->setCurrentIndex(row);
    }
}

void ConfigurePerGame::SetupConflictBanner() {
    m_conflict_banner = new QWidget(this);
    m_conflict_banner->setObjectName(QStringLiteral("ConflictBanner"));
    m_conflict_banner->setAttribute(Qt::WA_StyledBackground, true);
    m_conflict_banner->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);
    m_conflict_banner->setMinimumHeight(46);
    auto* banner_layout = new QHBoxLayout(m_conflict_banner);
    banner_layout->setContentsMargins(12, 8, 12, 8);
    banner_layout->setSpacing(12);
    m_conflict_label = new QLabel(m_conflict_banner);
    m_conflict_label->setObjectName(QStringLiteral("ConflictBannerLabel"));
    m_conflict_label->setWordWrap(true);
    m_conflict_label->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    m_conflict_fix_btn = new QPushButton(StormLang(QStringLiteral("Исправить"), QStringLiteral("Fix")), m_conflict_banner);
    m_conflict_fix_btn->setObjectName(QStringLiteral("ConflictBannerFixBtn"));
    m_conflict_fix_btn->setCursor(Qt::PointingHandCursor);
    m_conflict_fix_btn->setMinimumHeight(28);
    StormDesign::EnsureButtonTextFit(m_conflict_fix_btn);

    banner_layout->addWidget(m_conflict_label, 1, Qt::AlignVCenter);
    banner_layout->addWidget(m_conflict_fix_btn, 0, Qt::AlignVCenter);

    m_conflict_banner->setVisible(false);

    if (ui->verticalLayout_3) {
        ui->verticalLayout_3->insertWidget(std::max(0, ui->verticalLayout_3->count() - 1), m_conflict_banner);
    }

    connect(m_conflict_fix_btn, &QPushButton::clicked, this, [this]() {
        if (m_conflict_current_fix) {
            m_conflict_current_fix();
            ConfigurationShared::ReloadAllActiveWidgets();
            CheckConflicts();
        }
    });
}

void ConfigurePerGame::CheckConflicts() {
    if (!m_conflict_banner || !m_conflict_label) return;
    const auto conflicts = ConfigurationShared::SettingConflicts::DetectConflicts(true, title_id);
    if (conflicts.empty()) {
        m_conflict_banner->setVisible(false);
        m_conflict_current_fix = nullptr;
    } else {
        const auto& c = conflicts.front();
        const bool is_ru = UISettings::values.language.GetValue().rfind("ru", 0) == 0;
        m_conflict_label->setText(QStringLiteral("<b>%1:</b> %2")
            .arg(c.LocalizedTitle(is_ru))
            .arg(c.LocalizedMessage(is_ru)));
        m_conflict_current_fix = c.apply_fix;
        m_conflict_banner->setVisible(true);
    }
}
