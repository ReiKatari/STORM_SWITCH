// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "storm_switch/main_window_internal.h"
#include "video_core/capture/hw_recorder.h"
#include <cmath>
#include <QApplication>
#include <QScreen>
#include "storm_switch/common/storm_icons.h"
#include "storm_switch/common/storm_theme.h"
#include "storm_switch/post_processing_dialog.h"
#include "video_core/gpu.h"
#include "video_core/renderer_base.h"

void MainWindow::InitializeRecentFileMenuActions() {
    for (int i = 0; i < max_recent_files_item; ++i) {
        actions_recent_files[i] = new QAction(this);
        actions_recent_files[i]->setVisible(false);
        connect(actions_recent_files[i], &QAction::triggered, this, &MainWindow::OnMenuRecentFile);

        ui->menu_recent_files->addAction(actions_recent_files[i]);
    }
    ui->menu_recent_files->addSeparator();
    QAction* action_clear_recent_files = new QAction(this);
    action_clear_recent_files->setText(tr("&Clear Recent Files"));
    connect(action_clear_recent_files, &QAction::triggered, this, [this] {
        UISettings::values.recent_files.clear();
        UpdateRecentFiles();
    });
    ui->menu_recent_files->addAction(action_clear_recent_files);

    UpdateRecentFiles();
}

namespace MainWindowInternal {
QIcon CreateVectorMenuIcon(const QString& icon_type, const QColor& /*accent_color*/) {
    using StormIcons::IconId;
    if (icon_type.startsWith(QStringLiteral("save_slot_"))) {
        return StormIcons::Get(IconId::SaveDisk, 18);
    }
    if (icon_type.startsWith(QStringLiteral("load_slot_"))) {
        return StormIcons::Get(IconId::Folder, 18);
    }

    static const std::pair<const char*, IconId> kMap[] = {
        {"play", IconId::Play},
        {"pause", IconId::Pause},
        {"stop", IconId::Stop},
        {"restart", IconId::Refresh},
        {"gear", IconId::CustomizeGear},
        {"game_settings", IconId::Sliders},
        {"sliders", IconId::Sliders},
        {"search", IconId::Search},
        {"cloud_sync", IconId::CloudSync},
        {"camera", IconId::Camera},
        {"photo", IconId::Camera},
        {"translate", IconId::TranslateGlobe},
        {"terminal_log", IconId::TerminalLog},
        {"verify_shield", IconId::ShieldCheck},
        {"shield_bolt", IconId::BoltLightning},
        {"store_download", IconId::DownloadArrow},
        {"clear_shaders", IconId::TrashDelete},
        {"eraser", IconId::TrashDelete},
        {"format_wipe", IconId::TrashDelete},
        {"about_info", IconId::InfoCircle},
        {"guide_book", IconId::InfoCircle},
        {"faq_question", IconId::InfoCircle},
        {"key", IconId::KeyLock},
        {"key_cloud", IconId::CloudSync},
        {"key_zip", IconId::PackageBox},
        {"key_file", IconId::KeyLock},
        {"firmware_chip", IconId::Firmware},
        {"firmware_cloud", IconId::DownloadArrow},
        {"firmware_folder", IconId::Folder},
        {"firmware_zip", IconId::PackageBox},
        {"puzzle", IconId::Mods},
        {"mods_web", IconId::Mods},
        {"cheats_wand", IconId::Cheats},
        {"joycon", IconId::Gamepad},
        {"lobby_globe", IconId::NetworkOnline},
        {"create_room", IconId::NetworkOnline},
        {"connect_link", IconId::CloudSync},
        {"room_members", IconId::TabProfiles},
        {"leave_room", IconId::ClearClose},
        {"check_updates", IconId::UpdateArrow},
        {"nand_install", IconId::DownloadArrow},
        {"nand_manager", IconId::RamChip},
        {"data_storage", IconId::SaveDisk},
        {"load_file", IconId::PackageBox},
        {"load_folder", IconId::PlusFolder},
        {"open_folders", IconId::Folder},
        {"folder_root", IconId::Folder},
        {"folder_nand", IconId::Folder},
        {"folder_mods", IconId::Mods},
        {"folder_logs", IconId::TerminalLog},
        {"sd_card", IconId::SaveDisk},
        {"clock", IconId::Frametime},
        {"quick_save", IconId::SaveDisk},
        {"quick_load", IconId::Folder},
        {"save_slots", IconId::SaveDisk},
        {"load_slots", IconId::Folder},
        {"save_manager", IconId::SaveDisk},
        {"amiibo", IconId::TabAmiibo},
        {"amiibo_db", IconId::TabAmiibo},
        {"amiibo_cabinet", IconId::TabAmiibo},
        {"pencil", IconId::Sliders},
        {"restore_undo", IconId::Refresh},
        {"applets", IconId::PackageBox},
        {"mii_avatar", IconId::TabProfiles},
        {"user_profiles", IconId::TabProfiles},
        {"home", IconId::CatSystem},
        {"overlay_layers", IconId::TabShaders},
        {"shortcut_arrow", IconId::StarFavorite},
        {"desktop_screen", IconId::TabUi},
        {"app_launcher", IconId::ViewGrid},
        {"tas_bolt", IconId::BoltLightning},
        {"record", IconId::WarningTriangle},
        {"rewind_reset", IconId::Refresh},
        {"tas_tune", IconId::Sliders},
        {"fullscreen", IconId::ResolutionScale},
        {"single_window", IconId::TabUi},
        {"window_resize", IconId::ResolutionScale},
        {"res_720", IconId::ResolutionScale},
        {"res_900", IconId::ResolutionScale},
        {"res_1080", IconId::ResolutionScale},
        {"bug_debug", IconId::CatDebug},
        {"layout_mode", IconId::ViewGrid},
        {"tree_view", IconId::ViewList},
        {"grid_view", IconId::ViewGrid},
        {"carousel", IconId::ViewGrid},
        {"icon_size", IconId::TabUi},
        {"status_bar", IconId::Sliders},
        {"perf_gauge", IconId::FpsMeter},
        {"title_label", IconId::TagLabel},
        {"dependencies_cubes", IconId::PackageBox},
        {"exit", IconId::ClearClose},
    };
    for (const auto& [k, id] : kMap) {
        if (icon_type == QLatin1String(k)) {
            return StormIcons::Get(id, 18);
        }
    }
    return StormIcons::Get(IconId::CustomizeGear, 18);
}
} // namespace MainWindowInternal

void MainWindow::SetupMenuIcons() {
    QFont menu_font = ui->menubar->font();
    menu_font.setBold(true);
    ui->menubar->setFont(menu_font);

    auto clean_action_text = [](QAction* act) {
        if (!act) return;
        QString text = act->text();
        static const QRegularExpression emoji_re(QStringLiteral(R"(^[\p{So}\p{Sk}\x{FE0E}\x{FE0F}\x{200D}\s]+)"), QRegularExpression::UseUnicodePropertiesOption);
        text.remove(emoji_re);
        act->setText(text.trimmed());
    };

    auto make_checked_icon = [&](const QString& icon_type, const QColor& color, bool checked) -> QIcon {
        const QIcon base = CreateVectorMenuIcon(icon_type, color);
        if (!checked) {
            return base;
        }
        const qreal dpr = QApplication::primaryScreen() ? QApplication::primaryScreen()->devicePixelRatio() : 1.0;
        QPixmap pm = base.pixmap(QSize(18, 18), dpr);
        if (pm.isNull()) {
            return base;
        }
        const auto pal = StormTheme::GetThemePalette();
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setBrush(QColor(pal.accent));
        p.setPen(QPen(QColor(pal.surface), 1.2));
        p.drawEllipse(QRectF(11.5, 11.5, 6.0, 6.0));
        return QIcon(pm);
    };

    auto apply_action = [&](QAction* act, const QString& icon_type, const QColor& color) {
        if (!act) return;
        clean_action_text(act);
        if (act->isCheckable()) {
            act->setProperty("_stormIconType", icon_type);
            act->setProperty("_stormIconColor", color.name());
            act->setIcon(make_checked_icon(icon_type, color, act->isChecked()));
            if (!act->property("_stormCheckBadgeBound").toBool()) {
                act->setProperty("_stormCheckBadgeBound", true);
                connect(act, &QAction::toggled, this, [act, make_checked_icon](bool checked) {
                    const QString itype = act->property("_stormIconType").toString();
                    const QColor icol(act->property("_stormIconColor").toString());
                    act->setIcon(make_checked_icon(itype, icol.isValid() ? icol : QColor(QStringLiteral("#38BDF8")), checked));
                });
            }
        } else {
            act->setIcon(CreateVectorMenuIcon(icon_type, color));
        }
    };

    auto apply_menu = [&](QMenu* menu, const QString& icon_type, const QColor& color) {
        if (!menu) return;
        clean_action_text(menu->menuAction());
        menu->menuAction()->setIcon(CreateVectorMenuIcon(icon_type, color));
    };

    // Color definitions (vibrant standalone palette matching Screenshot 1)
    const QColor col_yellow(255, 193, 7);
    const QColor col_amber(255, 167, 38);
    const QColor col_blue(66, 165, 245);
    const QColor col_cyan(0, 229, 255);
    const QColor col_teal(38, 198, 218);
    const QColor col_green(102, 187, 106);
    const QColor col_lime(156, 204, 101);
    const QColor col_red(239, 83, 80);
    const QColor col_pink(236, 64, 122);
    const QColor col_purple(171, 71, 188);
    const QColor col_indigo(92, 107, 192);
    const QColor col_grey(176, 190, 197);

    // File Menu
    if (!quick_save_action) {
        ui->menu_File->insertSeparator(ui->action_Load_Amiibo);

        quick_save_action = new QAction(StormLang(
            QStringLiteral("Быстрое сохранение (Слот 1) (экспериментально)"),
            QStringLiteral("Quick Save (Slot 1) (experimental)"),
            QStringLiteral("Schnellspeichern (Slot 1) (experimentell)"),
            QStringLiteral("Sauvegarde rapide (Emplacement 1) (expérimental)"),
            QStringLiteral("快速保存 (槽位 1) (实验性)"),
            QStringLiteral("クイックセーブ (スロット 1) (実験的)")
        ), this);
        connect(quick_save_action, &QAction::triggered, this, &MainWindow::OnQuickSave);
        ui->menu_File->insertAction(ui->action_Load_Amiibo, quick_save_action);

        quick_load_action = new QAction(StormLang(
            QStringLiteral("Быстрая загрузка (Слот 1) (экспериментально)"),
            QStringLiteral("Quick Load (Slot 1) (experimental)"),
            QStringLiteral("Schnellladen (Slot 1) (experimentell)"),
            QStringLiteral("Chargement rapide (Emplacement 1) (expérimental)"),
            QStringLiteral("快速读取 (槽位 1) (实验性)"),
            QStringLiteral("クイックロード (スロット 1) (実験的)")
        ), this);
        connect(quick_load_action, &QAction::triggered, this, &MainWindow::OnQuickLoad);
        ui->menu_File->insertAction(ui->action_Load_Amiibo, quick_load_action);

        save_state_slots_menu = new QMenu(StormLang(
            QStringLiteral("Сохранить состояние в слот (экспериментально)"),
            QStringLiteral("Save State to Slot (experimental)"),
            QStringLiteral("Status in Slot speichern (experimentell)"),
            QStringLiteral("Sauvegarder l'état dans l'emplacement (expérimental)"),
            QStringLiteral("保存状态到槽位 (实验性)"),
            QStringLiteral("スロットにステートを保存 (実験的)")
        ), ui->menu_File);
        ui->menu_File->insertMenu(ui->action_Load_Amiibo, save_state_slots_menu);

        load_state_slots_menu = new QMenu(StormLang(
            QStringLiteral("Загрузить состояние из слота (экспериментально)"),
            QStringLiteral("Load State from Slot (experimental)"),
            QStringLiteral("Status aus Slot laden (experimentell)"),
            QStringLiteral("Charger l'état depuis l'emplacement (expérimental)"),
            QStringLiteral("从槽位读取状态 (实验性)"),
            QStringLiteral("スロットからステートをロード (実験的)")
        ), ui->menu_File);
        ui->menu_File->insertMenu(ui->action_Load_Amiibo, load_state_slots_menu);

        for (int i = 0; i < 10; ++i) {
            const int slot_num = i + 1;
            save_slot_actions[i] = save_state_slots_menu->addAction(
                tr("Слот %1").arg(slot_num), this, [this, slot_num]() {
                    OnSaveStateSlot(slot_num);
                });
            save_slot_actions[i]->setIcon(
                CreateVectorMenuIcon(QStringLiteral("save_slot_%1").arg(slot_num), col_teal));
            load_slot_actions[i] = load_state_slots_menu->addAction(
                tr("Слот %1").arg(slot_num), this, [this, slot_num]() {
                    OnLoadStateSlot(slot_num);
                });
            load_slot_actions[i]->setIcon(
                CreateVectorMenuIcon(QStringLiteral("load_slot_%1").arg(slot_num), col_blue));
        }
        // P0-22: Save State Manager appears once directly in File menu

        connect(save_state_slots_menu, &QMenu::aboutToShow, this, &MainWindow::RefreshSaveStateMenus);
        connect(load_state_slots_menu, &QMenu::aboutToShow, this, &MainWindow::RefreshSaveStateMenus);

        save_state_manager_action = new QAction(StormLang(
            QStringLiteral("Менеджер быстрых сохранений..."),
            QStringLiteral("Save State Manager..."),
            QStringLiteral("Schnellspeicher-Manager..."),
            QStringLiteral("Gestionnaire de sauvegardes rapides..."),
            QStringLiteral("快速保存管理器..."),
            QStringLiteral("クイックセーブマネージャー...")
        ), this);
        save_state_manager_action->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+M")));
        connect(save_state_manager_action, &QAction::triggered, this, &MainWindow::OnSaveStateManager);
        ui->menu_File->insertAction(ui->action_Load_Amiibo, save_state_manager_action);

        ui->menu_File->insertSeparator(ui->action_Load_Amiibo);
        RefreshSaveStateMenus();
    }

    apply_action(ui->action_Install_File_NAND, QStringLiteral("nand_install"), col_blue);
    apply_action(ui->action_Load_File, QStringLiteral("load_file"), col_yellow);
    apply_action(ui->action_Load_Folder, QStringLiteral("load_folder"), col_yellow);
    apply_menu(ui->menu_recent_files, QStringLiteral("clock"), col_teal);
    apply_action(quick_save_action, QStringLiteral("quick_save"), col_green);
    apply_action(quick_load_action, QStringLiteral("quick_load"), col_cyan);
    apply_menu(save_state_slots_menu, QStringLiteral("save_slots"), col_teal);
    apply_menu(load_state_slots_menu, QStringLiteral("load_slots"), col_blue);
    apply_action(save_state_manager_action, QStringLiteral("save_manager"), col_amber);
    apply_action(ui->action_Load_Amiibo, QStringLiteral("amiibo"), col_amber);
    apply_action(ui->action_Amiibo_Online_Database, QStringLiteral("amiibo_db"), col_cyan);
    apply_menu(ui->menuOpen_Eden_Folders, QStringLiteral("open_folders"), col_yellow);
    apply_action(ui->action_Root_Data_Folder, QStringLiteral("folder_root"), col_yellow);
    apply_action(ui->action_NAND_Folder, QStringLiteral("folder_nand"), col_blue);
    apply_action(ui->action_SDMC_Folder, QStringLiteral("sd_card"), col_amber);
    apply_action(ui->action_Mod_Folder, QStringLiteral("folder_mods"), col_purple);
    apply_action(ui->action_Log_Folder, QStringLiteral("folder_logs"), col_grey);
    apply_action(ui->action_Exit, QStringLiteral("exit"), col_red);

    // Emulation Menu
    apply_action(ui->action_Pause, QStringLiteral("pause"), col_amber);
    apply_action(ui->action_Stop, QStringLiteral("stop"), col_red);
    apply_action(ui->action_Restart, QStringLiteral("restart"), col_cyan);
    apply_action(ui->action_Configure, QStringLiteral("gear"), col_yellow);
    apply_action(ui->action_Configure_Current_Game, QStringLiteral("game_settings"), col_green);

    // View Menu
    apply_action(ui->action_Fullscreen, QStringLiteral("fullscreen"), col_indigo);
    apply_action(ui->action_Single_Window_Mode, QStringLiteral("single_window"), col_blue);
    apply_menu(ui->menu_Reset_Window_Size, QStringLiteral("window_resize"), col_blue);
    apply_action(ui->action_Reset_Window_Size_720, QStringLiteral("res_720"), col_blue);
    apply_action(ui->action_Reset_Window_Size_900, QStringLiteral("res_900"), col_indigo);
    apply_action(ui->action_Reset_Window_Size_1080, QStringLiteral("res_1080"), col_purple);
    apply_menu(ui->menu_View_Debugging, QStringLiteral("bug_debug"), col_amber);
    apply_menu(ui->menu_Game_List_Mode, QStringLiteral("layout_mode"), col_indigo);
    apply_action(ui->action_Tree_View, QStringLiteral("tree_view"), col_blue);
    apply_action(ui->action_Grid_View, QStringLiteral("grid_view"), col_indigo);
    apply_action(ui->action_Carousel_View, QStringLiteral("carousel"), col_pink);
    if (ui->action_Carousel_View) {
        ui->action_Carousel_View->setVisible(false);
    }

    apply_menu(ui->menuGame_Icon_Size, QStringLiteral("icon_size"), col_cyan);

    apply_action(ui->action_Show_Filter_Bar, QStringLiteral("search"), col_cyan);

    apply_action(ui->action_Show_Status_Bar, QStringLiteral("status_bar"), col_lime);

    apply_action(ui->action_Show_Performance_Overlay, QStringLiteral("perf_gauge"), col_amber);

    apply_action(ui->action_Nand_Manager, QStringLiteral("nand_manager"), col_cyan);
    apply_action(ui->action_Show_Game_Name, QStringLiteral("title_label"), col_teal);
    // Keep unique StormIcons assigned in CreateViewFeatureActions() intact (do not overwrite).

    // Tools Menu
    apply_menu(ui->menuInstall_Keys, QStringLiteral("key"), col_cyan);
    apply_action(ui->action_Install_Keys_Online, QStringLiteral("key_cloud"), col_cyan);
    apply_action(ui->action_Install_Keys_From_ZIP, QStringLiteral("key_zip"), col_blue);
    apply_action(ui->action_Install_Keys, QStringLiteral("key_file"), col_amber);
    apply_menu(ui->menuInstall_Firmware, QStringLiteral("firmware_chip"), col_purple);
    apply_action(ui->action_Firmware_Online, QStringLiteral("firmware_cloud"), col_cyan);
    apply_action(ui->action_Firmware_From_Folder, QStringLiteral("firmware_folder"), col_yellow);
    apply_action(ui->action_Firmware_From_ZIP, QStringLiteral("firmware_zip"), col_blue);
    apply_action(ui->action_Verify_installed_contents, QStringLiteral("verify_shield"), col_green);
    apply_action(ui->action_Data_Manager, QStringLiteral("data_storage"), col_teal);
    apply_menu(ui->menu_cabinet_applet, QStringLiteral("amiibo_cabinet"), col_cyan);
    apply_action(ui->action_Launch_Cabinet_Nickname_Owner, QStringLiteral("pencil"), col_cyan);
    apply_action(ui->action_Launch_Cabinet_Eraser, QStringLiteral("eraser"), col_red);
    apply_action(ui->action_Launch_Cabinet_Restorer, QStringLiteral("restore_undo"), col_green);
    apply_action(ui->action_Launch_Cabinet_Formatter, QStringLiteral("format_wipe"), col_amber);
    apply_menu(ui->menu_Applets, QStringLiteral("applets"), col_purple);
    apply_action(ui->action_Launch_PhotoViewer, QStringLiteral("photo"), col_purple);
    apply_action(ui->action_Launch_MiiEdit, QStringLiteral("mii_avatar"), col_indigo);
    apply_action(ui->action_Launch_Controller, QStringLiteral("joycon"), col_green);
    apply_action(ui->action_Launch_QLaunch, QStringLiteral("home"), col_teal);
    apply_action(ui->action_Enable_Overlay_Applet, QStringLiteral("overlay_layers"), col_cyan);
    apply_menu(ui->menu_Create_Shortcuts, QStringLiteral("shortcut_arrow"), col_blue);
    apply_action(ui->action_Desktop, QStringLiteral("desktop_screen"), col_blue);
    apply_action(ui->action_Application_Menu, QStringLiteral("app_launcher"), col_indigo);
    apply_action(ui->action_Capture_Screenshot, QStringLiteral("camera"), col_pink);
    apply_action(ui->action_Translate_Screen, QStringLiteral("translate"), col_cyan);
    apply_action(ui->action_Mod_Manager, QStringLiteral("puzzle"), col_purple);
    apply_action(ui->action_Cheats, QStringLiteral("cheats_wand"), col_cyan);
    apply_menu(ui->menuTAS, QStringLiteral("tas_bolt"), col_lime);
    apply_action(ui->action_TAS_Start, QStringLiteral("play"), col_green);
    apply_action(ui->action_TAS_Record, QStringLiteral("record"), col_red);
    apply_action(ui->action_TAS_Reset, QStringLiteral("rewind_reset"), col_amber);
    apply_action(ui->action_Configure_Tas, QStringLiteral("tas_tune"), col_grey);

        // Ensure Carousel view is hidden from View menu per Issue 6 (only Tree and Grid allowed)
    if (ui->action_Carousel_View) {
        ui->action_Carousel_View->setVisible(false);
    }

    // Direct access to key tools in Инструменты (menu_Tools) per Issue 6:
    if (!storm_games_world_action) {
        storm_games_world_action = new QAction(StormLang(
            QStringLiteral("STORM GAMES WORLD (Каталог игр)..."),
            QStringLiteral("STORM GAMES WORLD (Game Catalog)..."),
            QStringLiteral("STORM GAMES WORLD (Spielekatalog)..."),
            QStringLiteral("STORM GAMES WORLD (Catalogue de jeux)..."),
            QStringLiteral("STORM GAMES WORLD (游戏目录)..."),
            QStringLiteral("STORM GAMES WORLD (ゲームカタログ)...")
        ), this);
        storm_games_world_action->setShortcut(QKeySequence(QStringLiteral("Ctrl+G")));
    }

    if (!user_profiles_action) {
        user_profiles_action = new QAction(StormLang(
            QStringLiteral("Менеджер профилей пользователей..."),
            QStringLiteral("User Profiles Manager..."),
            QStringLiteral("Benutzerprofil-Manager..."),
            QStringLiteral("Gestionnaire de profils utilisateur..."),
            QStringLiteral("用户配置文件管理器..."),
            QStringLiteral("ユーザープロファイルマネージャー...")
        ), this);
        user_profiles_action->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+U")));
        connect(user_profiles_action, &QAction::triggered, this, [this]() {
            if (emulation_running) {
                return;
            }
            QDialog dlg(this);
            dlg.setWindowTitle(StormLang(QStringLiteral("Менеджер профилей пользователей"), QStringLiteral("User Profiles Manager")));
            auto* lay = new QVBoxLayout(&dlg);
            auto* pm = new ConfigureProfileManager(*QtCommon::system, &dlg);
            auto* bbox = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
            connect(bbox, &QDialogButtonBox::accepted, &dlg, [&dlg, pm] {
                pm->ApplyConfiguration();
                dlg.accept();
            });
            connect(bbox, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
            lay->addWidget(pm);
            lay->addWidget(bbox);
            dlg.resize(640, 480);
            if (dlg.exec() == QDialog::Accepted) {
                OnSaveConfig();
            }
        });
    }

    if (!settings_profiles_action) {
        settings_profiles_action = new QAction(StormLang(
            QStringLiteral("Профили настроек..."),
            QStringLiteral("Settings Profiles..."),
            QStringLiteral("Einstellungen-Profile..."),
            QStringLiteral("Profils des paramètres..."),
            QStringLiteral("设置配置文件..."),
            QStringLiteral("設定プロファイル...")
        ), this);
        settings_profiles_action->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+P")));
        connect(settings_profiles_action, &QAction::triggered, this, &MainWindow::OnOpenSettingsProfiles);
    }

    if (!auto_opt_action) {
        auto_opt_action = new QAction(StormLang(
            QStringLiteral("Авто-настройка и оптимизация (STORM GameFix)..."),
            QStringLiteral("Auto-Optimization and Fixes (STORM GameFix)..."),
            QStringLiteral("Auto-Optimierung und Fixes (STORM GameFix)..."),
            QStringLiteral("Auto-optimisation et correctifs (STORM GameFix)..."),
            QStringLiteral("自动设置与优化 (STORM GameFix)..."),
            QStringLiteral("自動設定と最適化 (STORM GameFix)...")
        ), this);
        auto_opt_action->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+F")));
        connect(auto_opt_action, &QAction::triggered, this, [this]() {
            const bool powered_on = QtCommon::system && QtCommon::system->IsPoweredOn();
            const u64 target_tid = powered_on ? QtCommon::system->GetApplicationProcessProgramID()
                                              : m_current_addons_title_id;
            const QString target_path = powered_on ? current_game_path
                                                   : QString::fromStdString(m_current_addons_game_path);
            ShowGameFixDialog(target_tid, target_path, true /* force_show */);
        });
    }

    if (!clear_shader_cache_action) {
        clear_shader_cache_action = new QAction(StormLang(
            QStringLiteral("Очистить кэш шейдеров..."),
            QStringLiteral("Clear Shader Cache..."),
            QStringLiteral("Shader-Cache leeren..."),
            QStringLiteral("Effacer le cache de shaders..."),
            QStringLiteral("清除着色器缓存..."),
            QStringLiteral("シェーダーキャッシュをクリア...")
        ), this);
        connect(clear_shader_cache_action, &QAction::triggered, this, [this]() {
            if (emulation_running) {
                return;
            }
            QMessageBox ask_box(this);
            ask_box.setWindowTitle(StormLang(
                QStringLiteral("Очистка кэша шейдеров"),
                QStringLiteral("Clear Shader Cache"),
                QStringLiteral("Shader-Cache leeren"),
                QStringLiteral("Effacer le cache de shaders"),
                QStringLiteral("清除着色器缓存"),
                QStringLiteral("シェーダーキャッシュをクリア")));
            ask_box.setText(StormLang(
                QStringLiteral("<b>Вы уверены, что хотите очистить кэш шейдеров?</b><br><br>Скомпилированные пайплайны шейдеров будут удалены и созданы заново при следующем запуске игр."),
                QStringLiteral("<b>Are you sure you want to clear the shader cache?</b><br><br>Compiled shader pipelines will be deleted and recreated on next launch.")));
            ask_box.setIcon(QMessageBox::Question);
            auto* ok_btn = ask_box.addButton(StormLang(QStringLiteral("Очистить"), QStringLiteral("Clear")), QMessageBox::AcceptRole);
            auto* cancel_btn = ask_box.addButton(StormCancelText(), QMessageBox::RejectRole);
            ok_btn->setMinimumWidth(124);
            ok_btn->setStyleSheet(QStringLiteral("padding-left: 24px; padding-right: 24px; min-width: 100px;"));
            if (cancel_btn) {
                cancel_btn->setMinimumWidth(108);
            }
            ask_box.exec();
            if (ask_box.clickedButton() == ok_btn) {
                const auto shader_cache_dir = Common::FS::GetEdenPath(Common::FS::EdenPath::ShaderDir);
                std::error_code ec;
                if (std::filesystem::exists(shader_cache_dir)) {
                    for (const auto& entry : std::filesystem::directory_iterator(shader_cache_dir, ec)) {
                        std::filesystem::remove_all(entry.path(), ec);
                    }
                }
                statusBar()->showMessage(StormLang(
                    QStringLiteral("Кэш шейдеров успешно очищен"),
                    QStringLiteral("Shader cache cleared successfully")), 4000);
            }
        });
    }

    if (!storm_save_sync_action) {
        storm_save_sync_action = new QAction(StormLang(
            QStringLiteral("Синхронизация сохранений (STORM SAVE SYNC)..."),
            QStringLiteral("Save Synchronization (STORM SAVE SYNC)..."),
            QStringLiteral("Spielstand-Synchronisierung (STORM SAVE SYNC)..."),
            QStringLiteral("Synchronisation des sauvegardes (STORM SAVE SYNC)..."),
            QStringLiteral("存档同步 (STORM SAVE SYNC)..."),
            QStringLiteral("セーブデータ同期 (STORM SAVE SYNC)...")
        ), this);
        storm_save_sync_action->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+S")));
    }

    if (!log_viewer_action) {
        log_viewer_action = new QAction(StormLang(
            QStringLiteral("Журнал работы..."),
            QStringLiteral("Log Viewer..."),
            QStringLiteral("Ereignisprotokoll..."),
            QStringLiteral("Journal des opérations..."),
            QStringLiteral("运行日志..."),
            QStringLiteral("動作ログ...")
        ), this);
        log_viewer_action->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+L")));
    }

    if (!post_processing_action) {
        post_processing_action = new QAction(StormLang(
            QStringLiteral("Эффекты постобработки..."),
            QStringLiteral("Post-Processing Effects..."),
            QStringLiteral("Nachbearbeitungseffekte..."),
            QStringLiteral("Effets de post-traitement..."),
            QStringLiteral("后处理效果..."),
            QStringLiteral("ポストプロセス効果...")), this);
        post_processing_action->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+E")));
        post_processing_action->setShortcutContext(Qt::ApplicationShortcut);
        post_processing_action->setToolTip(StormLang(
            QStringLiteral("Открыть менеджер однопроходной постобработки с 5 пресетами и 12 комбинируемыми эффектами."),
            QStringLiteral("Open the real-time single-pass post-processing manager with 5 presets and 12 stackable effects.")));
    }

    if (!flush_memory_action) {
        flush_memory_action = new QAction(StormLang(
            QStringLiteral("Очистить кэши памяти"),
            QStringLiteral("Flush Memory Caches"),
            QStringLiteral("Speicher-Caches leeren"),
            QStringLiteral("Vider les caches mémoire"),
            QStringLiteral("清理显存与缓冲缓存"),
            QStringLiteral("メモリキャッシュを解放")), this);
        flush_memory_action->setShortcut(QKeySequence(QStringLiteral("Ctrl+Alt+M")));
        flush_memory_action->setShortcutContext(Qt::ApplicationShortcut);
        flush_memory_action->setToolTip(StormLang(
            QStringLiteral("Запрашивает немедленную очистку VRAM, кэша текстур и буферов в конце текущего кадра."),
            QStringLiteral("Requests immediate VRAM, texture cache, and buffer cache cleanup at the end of the current frame.")));
    }

    // Apply icons
    apply_action(storm_games_world_action, QStringLiteral("store_download"), col_green);
    apply_action(ui->action_Install_File_NAND, QStringLiteral("nand_install"), col_blue);
    apply_action(user_profiles_action, QStringLiteral("user_profiles"), col_amber);
    apply_action(settings_profiles_action, QStringLiteral("sliders"), col_cyan);
    apply_action(auto_opt_action, QStringLiteral("shield_bolt"), col_cyan);
    apply_action(clear_shader_cache_action, QStringLiteral("clear_shaders"), col_red);
    apply_action(flush_memory_action, QStringLiteral("clear_shaders"), col_amber);
    apply_action(post_processing_action, QStringLiteral("sliders"), col_purple);
    apply_action(storm_save_sync_action, QStringLiteral("cloud_sync"), col_cyan);
    apply_action(log_viewer_action, QStringLiteral("terminal_log"), col_blue);
    apply_action(ui->action_Configure, QStringLiteral("gear"), col_yellow);

    // Re-populate menu_Tools in clean, non-duplicated logical groups with all restored tools
    ui->menu_Tools->clear();
    // Group 1: Ecosystem and Sync
    ui->menu_Tools->addAction(storm_games_world_action);
    ui->menu_Tools->addAction(storm_save_sync_action);
    ui->menu_Tools->addSeparator();

    // Group 2: User Profiles and Cache
    ui->menu_Tools->addAction(user_profiles_action);
    ui->menu_Tools->addAction(clear_shader_cache_action);
    ui->menu_Tools->addAction(flush_memory_action);
    ui->menu_Tools->addSeparator();

    // Group 3: Firmware, Keys and NAND Storage
    ui->menu_Tools->addMenu(ui->menuInstall_Keys);
    ui->menu_Tools->addMenu(ui->menuInstall_Firmware);
    ui->menu_Tools->addAction(ui->action_Verify_installed_contents);
    ui->menu_Tools->addAction(ui->action_Nand_Manager);
    ui->menu_Tools->addAction(ui->action_Data_Manager);
    ui->menu_Tools->addSeparator();

    // Group 4: Media, Mods, Cheats and Applets
    ui->menu_Tools->addAction(ui->action_Capture_Screenshot);
    ui->menu_Tools->addAction(ui->action_Translate_Screen);
    ui->menu_Tools->addAction(post_processing_action);
    ui->menu_Tools->addAction(ui->action_Mod_Manager);
    ui->menu_Tools->addAction(ui->action_Cheats);
    ui->menu_Tools->addMenu(ui->menu_cabinet_applet);
    ui->menu_Tools->addMenu(ui->menu_Applets);
    ui->menu_Tools->addMenu(ui->menuTAS);
    ui->menu_Tools->addSeparator();

    // Group 5: Shortcuts & Diagnostics
    ui->menu_Tools->addMenu(ui->menu_Create_Shortcuts);
    ui->menu_Tools->addAction(log_viewer_action);

    if (ui->menu_Emulation) {
        if (!ui->menu_Emulation->actions().contains(settings_profiles_action)) {
            ui->menu_Emulation->addAction(settings_profiles_action);
        }
        if (!ui->menu_Emulation->actions().contains(auto_opt_action)) {
            ui->menu_Emulation->addAction(auto_opt_action);
        }
    }
    // Multiplayer Menu
    apply_action(ui->action_View_Lobby, QStringLiteral("lobby_globe"), col_cyan);
    apply_action(ui->action_Start_Room, QStringLiteral("create_room"), col_green);
    apply_action(ui->action_Connect_To_Room, QStringLiteral("connect_link"), col_blue);
    apply_action(ui->action_Show_Room, QStringLiteral("room_members"), col_indigo);
    apply_action(ui->action_Leave_Room, QStringLiteral("leave_room"), col_red);

    // Help Menu
    apply_action(ui->action_Check_Updates, QStringLiteral("check_updates"), col_green);
    apply_action(ui->action_Open_Quickstart_Guide, QStringLiteral("guide_book"), col_blue);
    apply_action(ui->action_Open_FAQ, QStringLiteral("faq_question"), col_amber);
    apply_action(ui->action_Open_Mods_Page, QStringLiteral("mods_web"), col_purple);
    apply_action(ui->action_Eden_Dependencies, QStringLiteral("dependencies_cubes"), col_teal);
    apply_action(ui->action_About, QStringLiteral("about_info"), col_cyan);
}

void MainWindow::CreateViewFeatureActions() {
    if (action_quick_radial_overlay || !ui->menu_View) {
        return;
    }
    ui->menu_View->addSeparator();

    auto toggle_radial = [this]() {
        if (!quick_radial_overlay) {
            QuickRadialOverlay::Callbacks cb{};
            cb.on_quick_save = [this] { OnQuickSave(); };
            cb.on_quick_load = [this] { OnQuickLoad(); };
            cb.on_open_cheats = [this] { OnCheatsDialog(); };
            cb.on_open_bottleneck = [this] {
                auto* dlg = new BottleneckInspectorDialog(
                    this,
                    QtCommon::system ? QtCommon::system->GetApplicationProcessProgramID() : 0);
                dlg->setAttribute(Qt::WA_DeleteOnClose);
                dlg->show();
            };
            cb.on_dismiss = [this] {
                if (render_window) render_window->setFocus();
            };
            quick_radial_overlay = new QuickRadialOverlay(this, std::move(cb));
        }
        quick_radial_overlay->ToggleOverlay();
    };

    action_quick_radial_overlay = ui->menu_View->addAction(QString());
    action_quick_radial_overlay->setIcon(StormIcons::Get(StormIcons::IconId::QuickOverlay, 16));
    action_quick_radial_overlay->setShortcut(QKeySequence(QStringLiteral("Ctrl+Alt+O")));
    action_quick_radial_overlay->setShortcutContext(Qt::ApplicationShortcut);
    connect(action_quick_radial_overlay, &QAction::triggered, this, toggle_radial);

    action_bottleneck_inspector = ui->menu_View->addAction(QString());
    action_bottleneck_inspector->setIcon(StormIcons::Get(StormIcons::IconId::BottleneckGraph, 16));
    connect(action_bottleneck_inspector, &QAction::triggered, this, [this] {
        auto* dlg = new BottleneckInspectorDialog(
            this, QtCommon::system ? QtCommon::system->GetApplicationProcessProgramID() : 0);
        dlg->setAttribute(Qt::WA_DeleteOnClose);
        dlg->show();
    });

    action_toggle_gameplay_recording = ui->menu_View->addAction(QString());
    action_toggle_gameplay_recording->setIcon(StormIcons::Get(StormIcons::IconId::RecordVideo, 16));
    action_toggle_gameplay_recording->setCheckable(true);
    action_toggle_gameplay_recording->setShortcut(QKeySequence(QStringLiteral("Ctrl+Alt+R")));
    action_toggle_gameplay_recording->setShortcutContext(Qt::ApplicationShortcut);
    connect(action_toggle_gameplay_recording, &QAction::triggered, this, [this] {
        const bool active = CaptureControlsHelper::ToggleRecording(this, emulation_running);
        if (action_toggle_gameplay_recording) {
            action_toggle_gameplay_recording->setChecked(active);
        }
    });

    action_toggle_instant_replay_buffer = ui->menu_View->addAction(QString());
    action_toggle_instant_replay_buffer->setIcon(StormIcons::Get(StormIcons::IconId::Refresh, 16));
    action_toggle_instant_replay_buffer->setCheckable(true);
    connect(action_toggle_instant_replay_buffer, &QAction::triggered, this, [this] {
        const bool enabled =
            CaptureControlsHelper::ToggleInstantReplay(this, 30U, emulation_running);
        if (action_toggle_instant_replay_buffer) {
            action_toggle_instant_replay_buffer->setChecked(enabled);
        }
    });

    action_save_instant_replay = ui->menu_View->addAction(QString());
    action_save_instant_replay->setIcon(StormIcons::Get(StormIcons::IconId::InstantReplay, 16));
    action_save_instant_replay->setShortcut(QKeySequence(QStringLiteral("Ctrl+Alt+S")));
    action_save_instant_replay->setShortcutContext(Qt::ApplicationShortcut);
    connect(action_save_instant_replay, &QAction::triggered, this, [this] {
        (void)CaptureControlsHelper::SaveInstantReplayClip(this, 30U, emulation_running);
        if (action_toggle_instant_replay_buffer) {
            action_toggle_instant_replay_buffer->setChecked(
                VideoCore::HwRecorder::Instance().IsReplayEnabled());
        }
    });

    action_offline_ai_translator = ui->menu_View->addAction(QString());
    action_offline_ai_translator->setIcon(StormIcons::Get(StormIcons::IconId::AiTranslator, 16));
    connect(action_offline_ai_translator, &QAction::triggered, this, [this] {
        OfflineTranslatorHelper::ShowOfflineAiGlossaryDialog(
            this, QtCommon::system ? QtCommon::system->GetApplicationProcessProgramID() : 0);
    });

    RetranslateViewFeatureActions();
}

void MainWindow::RetranslateViewFeatureActions() {
    if (action_quick_radial_overlay) {
        action_quick_radial_overlay->setText(StormLang(
            QStringLiteral("Быстрое меню оверлея"),
            QStringLiteral("Quick Overlay Menu"),
            QStringLiteral("Schnell-Overlay-Menü"),
            QStringLiteral("Menu rapide"),
            QStringLiteral("快捷悬浮菜单"),
            QStringLiteral("クイックオーバーレイ")));
    }
    if (action_bottleneck_inspector) {
        action_bottleneck_inspector->setText(StormLang(
            QStringLiteral("Профилировщик кадров и диагностика..."),
            QStringLiteral("Frame Profiler and Diagnostics..."),
            QStringLiteral("Frame-Profiler und Diagnose..."),
            QStringLiteral("Profileur d'images et diagnostic..."),
            QStringLiteral("帧率分析与诊断..."),
            QStringLiteral("フレームプロファイラと診断...")));
    }
    if (action_toggle_gameplay_recording) {
        action_toggle_gameplay_recording->setText(StormLang(
            QStringLiteral("Запись геймплея"),
            QStringLiteral("Record Gameplay"),
            QStringLiteral("Gameplay aufnehmen"),
            QStringLiteral("Enregistrer le jeu"),
            QStringLiteral("录制游戏画面"),
            QStringLiteral("ゲームプレイ録画")));
    }
    if (action_toggle_instant_replay_buffer) {
        action_toggle_instant_replay_buffer->setText(StormLang(
            QStringLiteral("Буфер мгновенного повтора (30 с)"),
            QStringLiteral("Instant Replay Buffer (30s)"),
            QStringLiteral("Sofortwiederholungspuffer (30 s)"),
            QStringLiteral("Tampon de relecture (30 s)"),
            QStringLiteral("即时回放缓存（30 秒）"),
            QStringLiteral("インスタントリプレイバッファ（30秒）")));
    }
    if (action_save_instant_replay) {
        action_save_instant_replay->setText(StormLang(
            QStringLiteral("Сохранить мгновенный повтор (30 с)"),
            QStringLiteral("Save Instant Replay (30s)"),
            QStringLiteral("Sofortwiederholung speichern (30 s)"),
            QStringLiteral("Enregistrer la relecture (30 s)"),
            QStringLiteral("保存即时回放（30 秒）"),
            QStringLiteral("インスタントリプレイを保存（30秒）")));
    }
    if (action_offline_ai_translator) {
        action_offline_ai_translator->setText(StormLang(
            QStringLiteral("Автономный ИИ-переводчик и глоссарий..."),
            QStringLiteral("Offline AI Translator and Glossary..."),
            QStringLiteral("Offline-KI-Übersetzer und Glossar..."),
            QStringLiteral("Traducteur IA hors ligne et glossaire..."),
            QStringLiteral("离线 AI 翻译与术语表..."),
            QStringLiteral("オフライン AI 翻訳と用語集...")));
    }
}
