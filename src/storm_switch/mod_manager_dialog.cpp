#include "common/logging.h"
#include "storm_switch/common/storm_design_engine.h"
#include "storm_switch/common/storm_lang.h"
#include <QPainter>
#include <QPainterPath>
#include <thread>
#include "storm_switch/common/storm_theme.h"
#include "storm_switch/configuration/storm_ui_structure_helper.h"
// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <fstream>
#include <nlohmann/json.hpp>
#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QDirIterator>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QPixmap>
#include <QMimeData>
#include <QMessageBox>
#include <QPointer>
#include <QProgressDialog>
#include <QPushButton>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTabBar>
#include <QTableWidget>
#include <QUrl>
#include <QVBoxLayout>
#include "storm_switch/common/storm_lang.h"

#include <fmt/format.h>
#include "common/fs/fs.h"
#include "common/fs/path_util.h"
#include "common/hex_util.h"
#include "common/lz4_compression.h"
#include "common/settings.h"
#include "core/core.h"
#include "core/file_sys/card_image.h"
#include "core/file_sys/content_archive.h"
#include "core/file_sys/patch_manager.h"
#include "core/file_sys/registered_cache.h"
#include "core/file_sys/submission_package.h"
#include "core/file_sys/xts_archive.h"
namespace {
QString ModRgbaCss(const QString& hex, int alpha_255) {
    const QColor c(hex);
    const QColor v = c.isValid() ? c : QColor(14, 165, 233);
    return QStringLiteral("rgba(%1, %2, %3, %4)").arg(v.red()).arg(v.green()).arg(v.blue()).arg(alpha_255);
}
} // namespace
#include "core/frontend/framebuffer_layout.h"
#include "core/hle/service/filesystem/filesystem.h"
#include "core/loader/nso.h"
#include "qt_common/abstract/frontend.h"
#include "qt_common/config/uisettings.h"
#include "qt_common/util/mod.h"
#include "storm_switch/configuration/configure_gamebanana_mods.h"
#include "storm_switch/mod_manager_dialog.h"
#include "storm_switch/mod_compat_helper.h"
#include "storm_switch/configuration/storm_ui_structure_helper.h"


#ifdef _WIN32
#include <windows.h>
#endif

namespace {

enum class ModIconType {
    Up,
    Down,
    Folder,
    Zip,
    Lightning,
    Trash,
    Check,
    Cross,
};

QIcon MakeModIcon(ModIconType type, const QColor& color, int size = 16) {
    QPixmap pix(size, size);
    pix.fill(Qt::transparent);
    QPainter p(&pix);
    p.setRenderHint(QPainter::Antialiasing, true);
    QPen pen(color, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);

    switch (type) {
    case ModIconType::Up:
        p.drawLine(QPointF(8.0, 3.5), QPointF(8.0, 12.5));
        p.drawLine(QPointF(4.5, 7.0), QPointF(8.0, 3.5));
        p.drawLine(QPointF(11.5, 7.0), QPointF(8.0, 3.5));
        break;
    case ModIconType::Down:
        p.drawLine(QPointF(8.0, 3.5), QPointF(8.0, 12.5));
        p.drawLine(QPointF(4.5, 9.0), QPointF(8.0, 12.5));
        p.drawLine(QPointF(11.5, 9.0), QPointF(8.0, 12.5));
        break;
    case ModIconType::Folder: {
        QPainterPath path;
        path.moveTo(2.5, 5.0);
        path.lineTo(6.0, 5.0);
        path.lineTo(7.5, 6.5);
        path.lineTo(13.5, 6.5);
        path.lineTo(13.5, 12.5);
        path.lineTo(2.5, 12.5);
        path.closeSubpath();
        p.drawPath(path);
        break;
    }
    case ModIconType::Zip:
        p.drawRoundedRect(QRectF(3.0, 3.0, 10.0, 10.0), 2.0, 2.0);
        p.drawLine(QPointF(8.0, 3.0), QPointF(8.0, 7.0));
        p.drawLine(QPointF(7.0, 5.0), QPointF(9.0, 5.0));
        p.drawRect(QRectF(6.5, 8.0, 3.0, 4.0));
        break;
    case ModIconType::Lightning: {
        QPainterPath path;
        path.moveTo(8.5, 2.0);
        path.lineTo(4.5, 8.5);
        path.lineTo(8.0, 8.5);
        path.lineTo(7.0, 14.0);
        path.lineTo(12.0, 7.5);
        path.lineTo(8.5, 7.5);
        path.closeSubpath();
        p.setBrush(color);
        p.drawPath(path);
        break;
    }
    case ModIconType::Trash: {
        p.drawLine(QPointF(3.5, 4.5), QPointF(12.5, 4.5));
        p.drawLine(QPointF(6.0, 2.5), QPointF(10.0, 2.5));
        QPainterPath body;
        body.moveTo(4.5, 4.5);
        body.lineTo(5.5, 13.5);
        body.lineTo(10.5, 13.5);
        body.lineTo(11.5, 4.5);
        p.drawPath(body);
        p.drawLine(QPointF(7.0, 6.5), QPointF(7.0, 11.5));
        p.drawLine(QPointF(9.0, 6.5), QPointF(9.0, 11.5));
        break;
    }
    case ModIconType::Check:
        p.drawLine(QPointF(3.0, 8.0), QPointF(6.5, 11.5));
        p.drawLine(QPointF(6.5, 11.5), QPointF(13.0, 4.5));
        break;
    case ModIconType::Cross:
        p.drawLine(QPointF(4.0, 4.0), QPointF(12.0, 12.0));
        p.drawLine(QPointF(12.0, 4.0), QPointF(4.0, 12.0));
        break;
    }
    return QIcon(pix);
}

} // namespace

ModManagerDialog::ModManagerDialog(QWidget* parent, Core::System& system_, u64 title_id_,
                                   const QString& game_path_, const QString& game_name_)
    : QDialog(parent), system{system_}, title_id{title_id_}, game_path{game_path_},
      game_name{game_name_} {
    const QString display_title = game_name.isEmpty()
        ? QStringLiteral("0x%1").arg(title_id, 16, 16, QLatin1Char('0')).toUpper()
        : game_name;
    setWindowTitle(tr("STORM SWITCH - Менеджер модов: %1").arg(display_title));
    resize(1180, 720);
    setMinimumSize(880, 560);
    setAcceptDrops(true);

    setProperty("_stormDialogThemed", true);
    const StormTheme::Palette pal = StormTheme::GetThemePalette();
    setStyleSheet(StormDesign::BuildDialogStylesheet(pal));
    StormUI::StructureEngine::InstallEscDismiss(this);

    auto* main_layout = new QVBoxLayout(this);
    main_layout->setContentsMargins(12, 12, 12, 12);
    main_layout->setSpacing(10);

    tab_widget = new QTabWidget(this);
    QFont tab_font = font();
    tab_font.setBold(true);
    tab_widget->tabBar()->setFont(tab_font);

    // Tab 1: Priorities & Installed Mods
    auto* priority_tab = new QWidget(this);
    SetupPriorityTab(priority_tab);
    tab_widget->addTab(priority_tab, StormLang(QStringLiteral("Установленные моды"), QStringLiteral("Installed Mods")));

    // Tab 2: GameBanana online mods
    gamebanana_tab = new ConfigureGameBananaMods(system, title_id, game_name, nullptr, this);
    connect(gamebanana_tab, &ConfigureGameBananaMods::ModInstalled, this, &ModManagerDialog::RefreshModsList);
    tab_widget->addTab(gamebanana_tab, StormLang(QStringLiteral("Каталог GameBanana"), QStringLiteral("GameBanana Catalog")));

    // Tab 3: CNX17 Auto-Installer & Mod Package Builder
    auto* cnx_tab = new QWidget(this);
    SetupCnxBuilderTab(cnx_tab);
    tab_widget->addTab(cnx_tab, StormLang(QStringLiteral("Конструктор CNX"), QStringLiteral("CNX Builder")));

    main_layout->addWidget(tab_widget, 1);

    // Bottom Action Buttons
    auto* bottom_layout = new QHBoxLayout();
    bottom_layout->setSpacing(10);

    auto* open_folder_btn = new QPushButton(StormLang(QStringLiteral("Открыть папку модов"), QStringLiteral("Open Mods Folder")), this);
    open_folder_btn->setIcon(MakeModIcon(ModIconType::Folder, QColor(pal.textSecondary)));
    connect(open_folder_btn, &QPushButton::clicked, this, &ModManagerDialog::OnOpenModFolder);
    bottom_layout->addWidget(open_folder_btn);

    auto* gen_patch_btn = new QPushButton(StormLang(QStringLiteral("Генератор патчей 60/120 FPS и формата экрана..."), QStringLiteral("60/120 FPS and Aspect Ratio Patch Generator...")), this);
    gen_patch_btn->setIcon(MakeModIcon(ModIconType::Lightning, QColor(StormTheme::ContrastTextForHex(QStringLiteral("#047857")))));
    StormDesign::ApplyDynamicProperty(gen_patch_btn, "stormVariant", QStringLiteral("success"));
    connect(gen_patch_btn, &QPushButton::clicked, this, &ModManagerDialog::OnGenerateAutoPatch);
    bottom_layout->addWidget(gen_patch_btn);

    bottom_layout->addStretch(1);

    auto* cancel_btn = new QPushButton(StormCancelText(), this);
    cancel_btn->setProperty("isCancelButton", true);
    cancel_btn->setStyleSheet(StormCancelButtonStyle());
    cancel_btn->setCursor(Qt::PointingHandCursor);
    connect(cancel_btn, &QPushButton::clicked, this, &QDialog::reject);
    bottom_layout->addWidget(cancel_btn);

    auto* apply_btn = new QPushButton(StormLang(QStringLiteral("Сохранить приоритеты и применить"), QStringLiteral("Save and Apply Priorities")), this);
    const QString apply_fg = StormTheme::ContrastTextForHex(pal.accent);
    apply_btn->setIcon(MakeModIcon(ModIconType::Check, QColor(apply_fg)));
    apply_btn->setProperty("primary", true);
    StormDesign::ApplyDynamicProperty(apply_btn, "stormVariant", QStringLiteral("primary"));
    apply_btn->setCursor(Qt::PointingHandCursor);
    connect(apply_btn, &QPushButton::clicked, this, &ModManagerDialog::OnApplyAndClose);
    bottom_layout->addWidget(apply_btn);

    main_layout->addLayout(bottom_layout);

    RefreshModsList();
    StormUI::StructureEngine::ModernizeForm(this);
    StormUI::StructureEngine::InstallEscDismiss(this);
}

ModManagerDialog::~ModManagerDialog() {
    if (cnx_build_thread.joinable()) {
        cnx_build_thread.request_stop();
        cnx_build_thread.join();
    }
}

void ModManagerDialog::SetupPriorityTab(QWidget* tab) {
    const auto& pal = StormTheme::GetThemePalette();
    auto* layout = new QVBoxLayout(tab);
    layout->setContentsMargins(10, 10, 10, 10);
    layout->setSpacing(8);

    // Help banner
    auto* banner = new QLabel(
        tr("<b>Совет:</b> Перетаскивайте папки или ZIP-архивы модов прямо в это окно для быстрой установки.<br>"
           "Используйте кнопки «▲ Выше» и «▼ Ниже» для настройки порядка загрузки LayeredFS (верхние моды перекрывают файлы нижних)."),
        tab);
    banner->setStyleSheet(QStringLiteral("background: %1; border: 1px solid %2; border-radius: 6px; padding: 8px; color: %3;").arg(ModRgbaCss(pal.accent, 26), pal.border, pal.textPrimary));
    layout->addWidget(banner);

    auto* content_layout = new QHBoxLayout();
    content_layout->setSpacing(10);

    // Table of mods
    mod_table = new QTableWidget(tab);
    mod_table->setColumnCount(6);
    mod_table->verticalHeader()->setDefaultSectionSize(36);
    mod_table->setHorizontalHeaderLabels({
        StormLangStorm11(QStringLiteral("Приоритет"), QStringLiteral("Priority"), QStringLiteral("Priorität"), QStringLiteral("Priorité"), QStringLiteral("优先级"), QStringLiteral("우선순위"), QStringLiteral("優先度"), QStringLiteral("Prioridad"), QStringLiteral("Priorità"), QStringLiteral("Prioridade"), QStringLiteral("प्राथमिकता")),
        StormLangStorm11(QStringLiteral("Включен"), QStringLiteral("Enabled"), QStringLiteral("Aktiviert"), QStringLiteral("Activé"), QStringLiteral("已启用"), QStringLiteral("활성화됨"), QStringLiteral("有効"), QStringLiteral("Activado"), QStringLiteral("Abilitato"), QStringLiteral("Ativado"), QStringLiteral("सक्षम")),
        StormLangStorm11(QStringLiteral("Название мода"), QStringLiteral("Mod Name"), QStringLiteral("Mod-Name"), QStringLiteral("Nom du mod"), QStringLiteral("模组名称"), QStringLiteral("모드 이름"), QStringLiteral("Mod 名"), QStringLiteral("Nombre del mod"), QStringLiteral("Nome mod"), QStringLiteral("Nome do mod"), QStringLiteral("मॉड का नाम")),
        StormLangStorm11(QStringLiteral("Размер"), QStringLiteral("Size"), QStringLiteral("Größe"), QStringLiteral("Taille"), QStringLiteral("大小"), QStringLiteral("크기"), QStringLiteral("サイズ"), QStringLiteral("Tamaño"), QStringLiteral("Dimensione"), QStringLiteral("Tamanho"), QStringLiteral("आकार")),
        StormLangStorm11(QStringLiteral("Тип"), QStringLiteral("Type"), QStringLiteral("Typ"), QStringLiteral("Type"), QStringLiteral("类型"), QStringLiteral("유형"), QStringLiteral("タイプ"), QStringLiteral("Tipo"), QStringLiteral("Tipo"), QStringLiteral("Tipo"), QStringLiteral("प्रकार")),
        StormLangStorm11(QStringLiteral("Конфликты файлов LayeredFS"), QStringLiteral("LayeredFS Conflicts"), QStringLiteral("LayeredFS-Dateikonflikte"), QStringLiteral("Conflits de fichiers LayeredFS"), QStringLiteral("LayeredFS 文件冲突"), QStringLiteral("LayeredFS 파일 충돌"), QStringLiteral("LayeredFS ファイル競合"), QStringLiteral("Conflictos de LayeredFS"), QStringLiteral("Conflitti LayeredFS"), QStringLiteral("Conflitos de LayeredFS"), QStringLiteral("LayeredFS फ़ाइल विरोध"))
    });
    mod_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    mod_table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Fixed);
    mod_table->horizontalHeader()->resizeSection(1, 96);
    mod_table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Interactive);
    mod_table->horizontalHeader()->resizeSection(2, 240);
    mod_table->horizontalHeader()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    mod_table->horizontalHeader()->setSectionResizeMode(4, QHeaderView::ResizeToContents);
    mod_table->horizontalHeader()->setSectionResizeMode(5, QHeaderView::Stretch);
    mod_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    mod_table->setSelectionMode(QAbstractItemView::SingleSelection);
    mod_table->verticalHeader()->setVisible(false);

    connect(mod_table, &QTableWidget::itemChanged, this, &ModManagerDialog::OnItemChanged);

    content_layout->addWidget(mod_table, 1);

    // Side control buttons
    auto* btn_layout = new QVBoxLayout();
    btn_layout->setSpacing(8);

    btn_up = new QPushButton(StormLang(QStringLiteral("Выше"), QStringLiteral("Move Up")), tab);
    btn_up->setIcon(MakeModIcon(ModIconType::Up, QColor(pal.textPrimary)));
    btn_up->setStyleSheet(QStringLiteral("font-weight: bold;"));
    connect(btn_up, &QPushButton::clicked, this, &ModManagerDialog::OnMoveUp);
    btn_layout->addWidget(btn_up);

    btn_down = new QPushButton(StormLang(QStringLiteral("Ниже"), QStringLiteral("Move Down")), tab);
    btn_down->setIcon(MakeModIcon(ModIconType::Down, QColor(pal.textPrimary)));
    btn_down->setStyleSheet(QStringLiteral("font-weight: bold;"));
    connect(btn_down, &QPushButton::clicked, this, &ModManagerDialog::OnMoveDown);
    btn_layout->addWidget(btn_down);

    btn_layout->addSpacing(15);

    auto* btn_add_folder = new QPushButton(StormLang(QStringLiteral("Добавить папку..."), QStringLiteral("Add Folder...")), tab);
    btn_add_folder->setIcon(MakeModIcon(ModIconType::Folder, QColor(pal.textPrimary)));
    connect(btn_add_folder, &QPushButton::clicked, this, &ModManagerDialog::OnAddFolder);
    btn_layout->addWidget(btn_add_folder);

    auto* btn_add_zip = new QPushButton(StormLang(QStringLiteral("Добавить ZIP..."), QStringLiteral("Add ZIP...")), tab);
    btn_add_zip->setIcon(MakeModIcon(ModIconType::Zip, QColor(pal.textPrimary)));
    connect(btn_add_zip, &QPushButton::clicked, this, &ModManagerDialog::OnAddZip);
    btn_layout->addWidget(btn_add_zip);

    auto* btn_auto_patch = new QPushButton(StormLang(QStringLiteral("Авто-патч 60 FPS / Экран..."), QStringLiteral("Auto Patch 60 FPS / Aspect...")), tab);
    btn_auto_patch->setIcon(MakeModIcon(ModIconType::Lightning, QColor(pal.accent)));
    btn_auto_patch->setStyleSheet(QStringLiteral("color: %1; font-weight: bold;").arg(pal.accent));
    connect(btn_auto_patch, &QPushButton::clicked, this, &ModManagerDialog::OnGenerateAutoPatch);
    btn_layout->addWidget(btn_auto_patch);

    btn_delete = new QPushButton(StormLang(QStringLiteral("Удалить мод"), QStringLiteral("Delete Mod")), tab);
    btn_delete->setIcon(MakeModIcon(ModIconType::Trash, QColor(pal.is_light ? QStringLiteral("#991B1B") : QStringLiteral("#FCA5A5"))));
    StormDesign::ApplyDynamicProperty(btn_delete, "stormVariant", QStringLiteral("danger"));
    connect(btn_delete, &QPushButton::clicked, this, &ModManagerDialog::OnDeleteMod);
    btn_layout->addWidget(btn_delete);
    ModCompatHelper::AttachRollbackButtons(this, btn_layout, title_id, [this] { RefreshModsList(); });
    btn_layout->addStretch(1);
    content_layout->addLayout(btn_layout);

    layout->addLayout(content_layout);

    conflict_summary_lbl = new QLabel(tab);
    conflict_summary_lbl->setStyleSheet(QStringLiteral("font-size: 11px; color: %1;").arg(pal.textPrimary));
    layout->addWidget(conflict_summary_lbl);
}

void ModManagerDialog::RefreshModsList() {
    const auto& pal = StormTheme::GetThemePalette();
    mods_list.clear();
    mod_table->blockSignals(true);
    mod_table->setRowCount(0);

    const QString tid_str = QStringLiteral("%1").arg(title_id, 16, 16, QLatin1Char('0')).toUpper();
    const QString load_dir = QString::fromStdString(Common::FS::PathToUTF8String(
        Common::FS::GetEdenPath(Common::FS::EdenPath::LoadDir)));
    const QString game_load_dir = QDir(load_dir).filePath(tid_str);

    // Read mod_priorities.json
    std::vector<std::string> saved_priorities;
    const QString prio_path = QDir(game_load_dir).filePath(QStringLiteral("mod_priorities.json"));
    if (QFile::exists(prio_path)) {
        std::ifstream f(std::filesystem::path(Common::FS::ToU8String(prio_path.toUtf8().toStdString())));
        if (f.is_open()) {
            try {
                auto j = nlohmann::json::parse(f);
                if (j.contains("priorities") && j["priorities"].is_array()) {
                    for (const auto& item : j["priorities"]) {
                        if (item.is_string()) {
                            saved_priorities.push_back(item.get<std::string>());
                        }
                    }
                }
            } catch (const std::exception& e) {
                LOG_WARNING(Frontend, "ModManager: failed to parse saved mod priority list: {}", e.what());
            }
        }
    }

    const auto disabled = Settings::GetDisabledAddons(title_id);

    // Scan mods in load/<TitleID>/
    QDir dir(game_load_dir);
    if (dir.exists()) {
        const auto subdirs = dir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot);
        for (const auto& d : subdirs) {
            ModEntryInfo entry{};
            entry.name = d.fileName();
            entry.path = d.absoluteFilePath();
            entry.enabled = (std::find(disabled.begin(), disabled.end(), entry.name.toStdString()) == disabled.end());

            // Check type
            QDir mod_dir(entry.path);
            bool has_romfs = mod_dir.exists(QStringLiteral("romfs")) || mod_dir.exists(QStringLiteral("romfslite"));
            bool has_exefs = mod_dir.exists(QStringLiteral("exefs"));
            if (has_romfs && has_exefs) {
                entry.type = QStringLiteral("RomFS + ExeFS");
            } else if (has_romfs) {
                entry.type = QStringLiteral("LayeredFS (RomFS)");
            } else if (has_exefs) {
                entry.type = QStringLiteral("LayeredFS (ExeFS)");
            } else {
                entry.type = tr("Патч / Мод");
            }

            // Gather relative files and size
            qulonglong total_sz = 0;
            QDirIterator it(entry.path, QDir::Files, QDirIterator::Subdirectories);
            while (it.hasNext()) {
                QString abs_file = it.next();
                total_sz += it.fileInfo().size();
                QString rel_file = mod_dir.relativeFilePath(abs_file);
                entry.relative_files.push_back(rel_file.toLower().toStdString());
            }
            entry.size_bytes = total_sz;

            mods_list.push_back(std::move(entry));
        }
    }

    // Sort according to saved priorities
    std::stable_sort(mods_list.begin(), mods_list.end(), [&saved_priorities](const ModEntryInfo& a, const ModEntryInfo& b) {
        const auto a_it = std::find(saved_priorities.begin(), saved_priorities.end(), a.name.toStdString());
        const auto b_it = std::find(saved_priorities.begin(), saved_priorities.end(), b.name.toStdString());
        if (a_it != saved_priorities.end() && b_it != saved_priorities.end()) {
            return (a_it - saved_priorities.begin()) < (b_it - saved_priorities.begin());
        }
        if (a_it != saved_priorities.end()) return true;
        if (b_it != saved_priorities.end()) return false;
        return a.name < b.name;
    });

    DetectConflicts();

    for (size_t i = 0; i < mods_list.size(); ++i) {
        const auto& m = mods_list[i];
        int row = mod_table->rowCount();
        mod_table->insertRow(row);

        // Priority
        QString prio_text = (i == 0) ? tr("1 [Высший]") : QString::number(i + 1);
        auto* item_prio = new QTableWidgetItem(prio_text);
        item_prio->setTextAlignment(Qt::AlignCenter);
        item_prio->setFlags(item_prio->flags() & ~Qt::ItemIsEditable);
        if (i == 0) item_prio->setForeground(QColor(0, 210, 255));
        mod_table->setItem(row, 0, item_prio);

        // Centered checkbox widget in column 1 ("Enabled")
        auto* check_holder = new QWidget(mod_table);
        check_holder->setAttribute(Qt::WA_TranslucentBackground, true);
        check_holder->setStyleSheet(QStringLiteral("background: transparent;"));
        auto* check_layout = new QHBoxLayout(check_holder);
        check_layout->setContentsMargins(0, 0, 0, 0);
        check_layout->setAlignment(Qt::AlignCenter);
        auto* cb = new QCheckBox(check_holder);
        cb->setChecked(m.enabled);
        cb->setCursor(Qt::PointingHandCursor);
        const size_t mod_idx = i;
        connect(cb, &QCheckBox::toggled, this, [this, mod_idx](bool checked) {
            if (mod_idx >= mods_list.size()) return;
            mods_list[mod_idx].enabled = checked;
            DetectConflicts();
            for (size_t k = 0; k < mods_list.size(); ++k) {
                if (auto* conf_item = mod_table->item(static_cast<int>(k), 5)) {
                    conf_item->setText(mods_list[k].conflict_warning);
                    const bool has_conflict = !mods_list[k].conflict_warning.startsWith(QLatin1String("Нет")) &&
                                              !mods_list[k].conflict_warning.startsWith(QLatin1String("No"));
                    conf_item->setForeground(has_conflict ? QColor(245, 158, 11) : QColor(52, 211, 153));
                }
            }
        });
        check_layout->addWidget(cb);
        mod_table->setCellWidget(row, 1, check_holder);

        // Name
        auto* item_name = new QTableWidgetItem(m.name);
        item_name->setFlags(item_name->flags() & ~Qt::ItemIsEditable);
        item_name->setFont(QFont(font().family(), font().pointSize(), QFont::DemiBold));
        mod_table->setItem(row, 2, item_name);

        // Size
        auto* item_size = new QTableWidgetItem(StormFormat::ReadableByteSize(m.size_bytes));
        item_size->setTextAlignment(Qt::AlignCenter);
        item_size->setFlags(item_size->flags() & ~Qt::ItemIsEditable);
        item_size->setForeground(QColor(pal.textSecondary));
        mod_table->setItem(row, 3, item_size);

        // Type
        auto* item_type = new QTableWidgetItem(m.type);
        item_type->setTextAlignment(Qt::AlignCenter);
        item_type->setFlags(item_type->flags() & ~Qt::ItemIsEditable);
        item_type->setForeground(QColor(pal.textSecondary));
        mod_table->setItem(row, 4, item_type);

        // Conflict
        auto* item_conf = new QTableWidgetItem(m.conflict_warning);
        item_conf->setFlags(item_conf->flags() & ~Qt::ItemIsEditable);
        if (m.conflict_warning.contains(QLatin1Char(':')) || m.conflict_warning.contains(QLatin1String("Перекрывает")) || m.conflict_warning.contains(QLatin1String("Overrides"))) {
            item_conf->setForeground(QColor(245, 158, 11)); // Amber
        } else {
            item_conf->setForeground(QColor(52, 211, 153)); // Emerald
        }
        mod_table->setItem(row, 5, item_conf);
    }

    mod_table->blockSignals(false);
}

void ModManagerDialog::DetectConflicts() {
    int total_conflicts = 0;
    for (size_t i = 0; i < mods_list.size(); ++i) {
        mods_list[i].conflict_warning = StormLang(QStringLiteral("Нет конфликтов"), QStringLiteral("No conflicts"));
        if (!mods_list[i].enabled) continue;

        for (size_t j = 0; j < mods_list.size(); ++j) {
            if (i == j || !mods_list[j].enabled) continue;

            for (const auto& file_a : mods_list[i].relative_files) {
                if (file_a == "mod_priorities.json") continue;
                if (std::find(mods_list[j].relative_files.begin(), mods_list[j].relative_files.end(), file_a) != mods_list[j].relative_files.end()) {
                    total_conflicts++;
                    if (i < j) {
                        mods_list[i].conflict_warning = StormLang(QStringLiteral("Перекрывает файлы в «%1» (%2)"), QStringLiteral(R"(Overrides files in "%1" (%2))")).arg(mods_list[j].name).arg(QString::fromStdString(file_a));
                    } else {
                        mods_list[i].conflict_warning = StormLang(QStringLiteral("Файлы перекрываются модом «%1» (низкий приоритет)"), QStringLiteral(R"(Files overridden by "%1" (lower priority))")).arg(mods_list[j].name);
                    }
                    break;
                }
            }
            if (!mods_list[i].conflict_warning.startsWith(QLatin1String("Нет")) && !mods_list[i].conflict_warning.startsWith(QLatin1String("No"))) break;
        }
    }

    const int ver_mismatches = ModCompatHelper::AnnotateModCompatibility(title_id, game_name, mods_list);
    if (total_conflicts > 0 || ver_mismatches > 0) {
        conflict_summary_lbl->setText(tr("Пересечений файлов: %1 | Несовместимых версий модов: %2. Проверьте приоритет и версии.").arg(total_conflicts).arg(ver_mismatches));
        const auto pal = StormTheme::GetThemePalette();
        conflict_summary_lbl->setStyleSheet(QStringLiteral("font-size: 11px; color: %1;").arg(pal.is_light ? QStringLiteral("#B45309") : QStringLiteral("#F59E0B")));
    } else {
        const auto pal = StormTheme::GetThemePalette();
        conflict_summary_lbl->setText(tr("Пересечений файлов между активными модами не обнаружено. Все моды загружаются бесконфликтно."));
        conflict_summary_lbl->setStyleSheet(QStringLiteral("font-size: 11px; color: %1;").arg(pal.is_light ? QStringLiteral("#047857") : QStringLiteral("#34D399")));
    }
}

void ModManagerDialog::OnMoveUp() {
    int row = mod_table->currentRow();
    if (row <= 0 || row >= static_cast<int>(mods_list.size())) return;

    std::swap(mods_list[row], mods_list[row - 1]);
    SavePriorities();
    RefreshModsList();
    mod_table->selectRow(row - 1);
}

void ModManagerDialog::OnMoveDown() {
    int row = mod_table->currentRow();
    if (row < 0 || row >= static_cast<int>(mods_list.size()) - 1) return;

    std::swap(mods_list[row], mods_list[row + 1]);
    SavePriorities();
    RefreshModsList();
    mod_table->selectRow(row + 1);
}

void ModManagerDialog::OnItemChanged(QTableWidgetItem* item) {
    if (!item || item->column() != 1) return;
    int row = item->row();
    if (row >= 0 && row < static_cast<int>(mods_list.size())) {
        mods_list[row].enabled = (item->checkState() == Qt::Checked);
        DetectConflicts();
        for (size_t i = 0; i < mods_list.size(); ++i) {
            auto* conf_item = mod_table->item(static_cast<int>(i), 5);
            if (conf_item) {
                conf_item->setText(mods_list[i].conflict_warning);
                if (!mods_list[i].conflict_warning.startsWith(QLatin1String("Нет")) && !mods_list[i].conflict_warning.startsWith(QLatin1String("No"))) {
                    conf_item->setForeground(QColor(245, 158, 11));
                } else {
                    conf_item->setForeground(QColor(52, 211, 153));
                }
            }
        }
    }
}

void ModManagerDialog::OnAddFolder() {
    const QString path = QFileDialog::getExistingDirectory(
        this, tr("Выберите папку мода"), QStandardPaths::writableLocation(QStandardPaths::DownloadLocation));
    if (path.isEmpty()) return;

    InstallDroppedPath(path);
    RefreshModsList();
}

void ModManagerDialog::OnAddZip() {
    const QString path = QFileDialog::getOpenFileName(
        this, tr("Выберите архив с модом"), QStandardPaths::writableLocation(QStandardPaths::DownloadLocation),
        tr("Архивы модов (*.zip *.7z *.rar *.tar.gz *.tar.xz);;Все файлы (*.*)"));
    if (path.isEmpty()) return;

    InstallDroppedPath(path);
    RefreshModsList();
}

void ModManagerDialog::InstallDroppedPath(const QString& path) {
    QFileInfo fi(path);
    if (!fi.exists()) return;

    const QString default_name = fi.isDir() ? fi.fileName() : fi.baseName();
    QString safe_name = default_name;
    safe_name = safe_name.replace(QRegularExpression(QStringLiteral("[\\\\/:*?\"<>|]")), QStringLiteral("_")).trimmed();
    if (safe_name.isEmpty()) safe_name = QStringLiteral("CustomMod");

    const auto target_load_dir = Common::FS::GetEdenPath(Common::FS::EdenPath::LoadDir) /
                                 fmt::format("{:016X}", title_id) / safe_name.toStdString();

    if (fi.isDir()) {
        const bool ok = QtCommon::Mod::OrganizeModStructure(
            std::filesystem::path(path.toStdString()), target_load_dir);
        if (ok) {
            QMessageBox::information(this, tr("Мод установлен"), tr("Мод «%1» успешно установлен!").arg(safe_name));
        } else {
            QMessageBox::warning(this, tr("Ошибка"), tr("Не удалось распознать структуру мода в папке %1").arg(path));
        }
    } else {
        auto* progress = new QProgressDialog(
            tr("Распаковка архива мода «%1»...").arg(safe_name), tr("Отмена"), 0, 0, this);
        progress->setWindowModality(Qt::NonModal);
        progress->setAutoClose(false);
        progress->setAutoReset(false);
        progress->show();

        QPointer<QProgressDialog> safe_progress(progress);
        auto user_canceled = std::make_shared<bool>(false);

        // A-15: asynchronous archive extraction with progress reporting and cancellation.
        QPointer<QObject> job = QtCommon::Mod::ExtractModAsync(
            this, path,
            [this, target_load_dir, safe_name, safe_progress, user_canceled](
                const QString& extracted, const QString& error_msg) {
                if (safe_progress) {
                    safe_progress->close();
                    safe_progress->deleteLater();
                }
                if (*user_canceled) {
                    if (!extracted.isEmpty()) {
                        std::error_code ec;
                        std::filesystem::remove_all(std::filesystem::path(extracted.toStdString()), ec);
                    }
                    return;
                }
                if (extracted.isEmpty()) {
                    if (!error_msg.isEmpty()) {
                        QtCommon::Frontend::Critical(tr("Mod Extract Failed"), error_msg);
                    }
                    return;
                }
                const bool ok = QtCommon::Mod::OrganizeModStructure(
                    std::filesystem::path(extracted.toStdString()), target_load_dir);
                std::error_code ec;
                std::filesystem::remove_all(std::filesystem::path(extracted.toStdString()), ec);
                RefreshModsList();
                if (ok) {
                    QMessageBox::information(this, tr("Мод установлен"), tr("Мод «%1» успешно извлечен и установлен!").arg(safe_name));
                } else {
                    QMessageBox::warning(this, tr("Ошибка"), tr("Не удалось структурировать распакованный мод из архива."));
                }
            },
            [safe_progress](int percent) {
                if (!safe_progress) {
                    return;
                }
                if (percent < 0) {
                    safe_progress->setRange(0, 0);
                } else {
                    if (safe_progress->maximum() != 100) {
                        safe_progress->setRange(0, 100);
                    }
                    safe_progress->setValue(percent);
                }
            });

        connect(progress, &QProgressDialog::canceled, this, [job, safe_progress, user_canceled]() {
            *user_canceled = true;
            if (job) {
                job->deleteLater();
            }
            if (safe_progress) {
                safe_progress->deleteLater();
            }
        });
    }
}

void ModManagerDialog::OnDeleteMod() {
    int row = mod_table->currentRow();
    if (row < 0 || row >= static_cast<int>(mods_list.size())) return;

    const auto& m = mods_list[row];
    auto ans = QMessageBox::question(
        this, tr("Удаление мода"),
        tr("Вы уверены, что хотите полностью удалить мод «%1» с диска?").arg(m.name),
        QMessageBox::Yes | QMessageBox::No);
    if (ans == QMessageBox::Yes) {
        std::error_code ec;
        std::filesystem::remove_all(std::filesystem::path(m.path.toStdString()), ec);
        RefreshModsList();
    }
}

void ModManagerDialog::OnOpenModFolder() {
    const QString load_dir = QString::fromStdString(Common::FS::PathToUTF8String(
        Common::FS::GetEdenPath(Common::FS::EdenPath::LoadDir)));
    const QString tid_str = QStringLiteral("%1").arg(title_id, 16, 16, QLatin1Char('0')).toUpper();
    const QString game_mod_dir = QDir(load_dir).filePath(tid_str);
    QDir().mkpath(game_mod_dir);
    QDesktopServices::openUrl(QUrl::fromLocalFile(game_mod_dir));
}

void ModManagerDialog::dragEnterEvent(QDragEnterEvent* event) {
    if (event->mimeData()->hasUrls()) {
        event->acceptProposedAction();
    }
}

void ModManagerDialog::dropEvent(QDropEvent* event) {
    const auto urls = event->mimeData()->urls();
    for (const auto& url : urls) {
        if (url.isLocalFile()) {
            InstallDroppedPath(url.toLocalFile());
        }
    }
    RefreshModsList();
}

void ModManagerDialog::SavePriorities() {
    const QString tid_str = QStringLiteral("%1").arg(title_id, 16, 16, QLatin1Char('0')).toUpper();
    const QString load_dir = QString::fromStdString(Common::FS::PathToUTF8String(
        Common::FS::GetEdenPath(Common::FS::EdenPath::LoadDir)));
    const QString game_load_dir = QDir(load_dir).filePath(tid_str);
    QDir().mkpath(game_load_dir);

    nlohmann::json j;
    auto prio_array = nlohmann::json::array();
    for (const auto& m : mods_list) {
        prio_array.push_back(m.name.toStdString());
    }
    j["priorities"] = prio_array;

    const QString prio_file = QDir(game_load_dir).filePath(QStringLiteral("mod_priorities.json"));
    std::ofstream f(std::filesystem::path(Common::FS::ToU8String(prio_file.toUtf8().toStdString())), std::ios::trunc);
    if (f.is_open()) {
        f << std::setw(2) << j << std::endl;
    }
}

void ModManagerDialog::OnApplyAndClose() {
    SavePriorities();

    std::scoped_lock disabled_lock{Settings::disabled_addons_mutex};
    auto& disabled = Settings::values.disabled_addons[title_id];
    for (const auto& m : mods_list) {
        const std::string name_std = m.name.toStdString();
        auto it = std::find(disabled.begin(), disabled.end(), name_std);
        if (!m.enabled && it == disabled.end()) {
            disabled.push_back(name_std);
        } else if (m.enabled && it != disabled.end()) {
            disabled.erase(it);
        }
    }

    UISettings::values.is_game_list_reload_pending.exchange(true);
    accept();
}

void ModManagerDialog::OnGenerateAutoPatch() {
    const auto pal = StormTheme::GetThemePalette();
    QDialog dlg(this);
    dlg.setWindowTitle(StormLang(QStringLiteral("Генератор патчей 60/120 FPS и формата экрана"), QStringLiteral("60/120 FPS and Aspect Ratio Patch Generator")));
    dlg.setMinimumWidth(560);
    dlg.setStyleSheet(StormDesign::BuildDialogStylesheet(pal) + QStringLiteral(
        "QGroupBox { border: 1px solid %1; border-radius: 8px; margin-top: 10px; padding-top: 12px; color: %2; font-weight: bold; }"
        "QGroupBox::title { subcontrol-origin: margin; left: 10px; padding: 0 5px; }"
    ).arg(pal.border, pal.accent));

    auto* vbox = new QVBoxLayout(&dlg);
    vbox->setContentsMargins(14, 14, 14, 14);
    vbox->setSpacing(12);

    auto* desc = new QLabel(
        tr("Автоматическое создание ExeFS-мода (<b>.pchtxt</b>) и настройка 3D-камеры / разблокировки FPS для игры <b>%1</b>.")
            .arg(game_name.isEmpty() ? QStringLiteral("0x%1").arg(title_id, 16, 16, QLatin1Char('0')).toUpper() : game_name),
        &dlg);
    desc->setWordWrap(true);
    desc->setStyleSheet(QStringLiteral("background: %1; border: 1px solid %2; border-radius: 6px; padding: 8px; color: %3;").arg(ModRgbaCss(pal.accent, 26), pal.border, pal.textPrimary));
    vbox->addWidget(desc);

    // Aspect Ratio Group (All 17 variants)
    auto* aspect_group = new QGroupBox(StormLang(QStringLiteral("Формат экрана и 3D-камера"), QStringLiteral("Aspect Ratio and 3D Camera")), &dlg);
    auto* aspect_layout = new QVBoxLayout(aspect_group);
    auto* aspect_combo = new QComboBox(aspect_group);

    struct AspectOption {
        Settings::AspectRatio ratio;
        QString tag;
        QString label;
    };
    const std::vector<AspectOption> aspect_options = {
        {Settings::AspectRatio::R16_9,       QStringLiteral("16x9"),     tr("16:9 - Стандартный экран (FullHD / QHD / 4K)")},
        {Settings::AspectRatio::R16_10,      QStringLiteral("16x10"),    tr("16:10 - Steam Deck / Ноутбуки WUXGA")},
        {Settings::AspectRatio::R21_9,       QStringLiteral("21x9"),     tr("21:9 - Ультраширокий UltraWide (2560x1080 / 3440x1440)")},
        {Settings::AspectRatio::R32_9,       QStringLiteral("32x9"),     tr("32:9 - Супер-ультраширокий Super UltraWide (5120x1440)")},
        {Settings::AspectRatio::R4_3,        QStringLiteral("4x3"),      tr("4:3 - Классический экран")},
        {Settings::AspectRatio::R18_9,       QStringLiteral("18x9"),     tr("18:9 - Univisium (2:1)")},
        {Settings::AspectRatio::R19_5_9,     QStringLiteral("19_5x9"),   tr("19.5:9 - Современные смартфоны / OLED")},
        {Settings::AspectRatio::R20_9,       QStringLiteral("20x9"),     tr("20:9 - Широкий киноформат / Смартфоны")},
        {Settings::AspectRatio::R21_10,      QStringLiteral("21x10"),    tr("21:10 - Широкий 16:10")},
        {Settings::AspectRatio::R24_10,      QStringLiteral("24x10"),    tr("24:10 - UltraWide+ (3840x1600)")},
        {Settings::AspectRatio::R32_10,      QStringLiteral("32x10"),    tr("32:10 - Super UltraWide (3840x1200)")},
        {Settings::AspectRatio::R48_9,       QStringLiteral("48x9"),     tr("48:9 - Три монитора Surround (3x 16:9)")},
        {Settings::AspectRatio::R3_2,        QStringLiteral("3x2"),      tr("3:2 - Портативные дисплеи / Surface")},
        {Settings::AspectRatio::R5_4,        QStringLiteral("5x4"),      tr("5:4 - Мониторы SXGA (1280x1024)")},
        {Settings::AspectRatio::R1_1,        QStringLiteral("1x1"),      tr("1:1 - Квадратный формат")},
        {Settings::AspectRatio::Auto_Window, QStringLiteral("AutoWin"),  tr("Авто по размеру окна - Честный 3D-формат")},
        {Settings::AspectRatio::Stretch,     QStringLiteral("Stretch"),  tr("Растянуть во всё окно (Stretch)")},
    };

    const auto current_aspect = Settings::values.aspect_ratio.GetValue();
    int initial_aspect_idx = 2; // Default to 21:9 in patch generator if currently 16:9
    for (size_t i = 0; i < aspect_options.size(); ++i) {
        aspect_combo->addItem(aspect_options[i].label, static_cast<u32>(aspect_options[i].ratio));
        if (aspect_options[i].ratio == current_aspect && current_aspect != Settings::AspectRatio::R16_9) {
            initial_aspect_idx = static_cast<int>(i);
        }
    }
    aspect_combo->setCurrentIndex(initial_aspect_idx);
    aspect_layout->addWidget(aspect_combo);

    auto* chk_3d_frustum = new QCheckBox(
        tr("Патчить матрицу 3D-камеры в NSO (.rodata/.data) без растяжения моделей"), aspect_group);
    chk_3d_frustum->setChecked(true);
    aspect_layout->addWidget(chk_3d_frustum);
    vbox->addWidget(aspect_group);

    // FPS Unlock Group
    auto* fps_group = new QGroupBox(StormLang(QStringLiteral("Разблокировка частоты кадров (FPS Unlock)"), QStringLiteral("Frame Rate Unlock (FPS Unlock)")), &dlg);
    auto* fps_layout = new QVBoxLayout(fps_group);
    auto* fps_combo = new QComboBox(fps_group);
    fps_combo->addItem(tr("60 FPS - Разблокировка VSync и лимита 30 FPS"), 60);
    fps_combo->addItem(tr("90 FPS - Разблокировка 60 FPS + ускорение 150%"), 90);
    fps_combo->addItem(tr("120 FPS - Разблокировка 60 FPS + Генерация кадров LSFG x2"), 120);
    fps_combo->addItem(tr("240 FPS - Разблокировка 60 FPS + Генерация кадров LSFG x4"), 240);
    fps_combo->addItem(tr("Без изменения FPS (только патч формата экрана)"), 0);
    fps_combo->setCurrentIndex(0);
    fps_layout->addWidget(fps_combo);
    vbox->addWidget(fps_group);

    auto* btn_row = new QHBoxLayout();
    btn_row->addStretch(1);
    auto* cancel_b = new QPushButton(StormCancelText(), &dlg);
    cancel_b->setProperty("isCancelButton", true);
    cancel_b->setStyleSheet(StormCancelButtonStyle());
    cancel_b->setCursor(Qt::PointingHandCursor);
    connect(cancel_b, &QPushButton::clicked, &dlg, &QDialog::reject);
    btn_row->addWidget(cancel_b);

    auto* create_b = new QPushButton(StormLang(QStringLiteral("Сгенерировать и активировать патч"), QStringLiteral("Generate and Apply Patch")), &dlg);
    StormDesign::ApplyDynamicProperty(create_b, "stormVariant", QStringLiteral("primary"));
    connect(create_b, &QPushButton::clicked, &dlg, &QDialog::accept);
    btn_row->addWidget(create_b);
    vbox->addLayout(btn_row);

    if (dlg.exec() != QDialog::Accepted) {
        return;
    }

    const int sel_aspect_idx = std::clamp(aspect_combo->currentIndex(), 0, static_cast<int>(aspect_options.size()) - 1);
    const auto chosen_aspect = aspect_options[sel_aspect_idx].ratio;
    const QString aspect_tag = aspect_options[sel_aspect_idx].tag;
    const int target_fps = fps_combo->currentData().toInt();
    const bool patch_3d = chk_3d_frustum->isChecked();

    // Apply live runtime settings
    Settings::values.aspect_ratio.SetValue(chosen_aspect);
    Settings::values.auto_aspect_ratio_patch.SetValue(patch_3d);
    if (target_fps >= 60) {
        Settings::values.auto_60fps_unlock.SetValue(true);
        if (target_fps == 90) {
            Settings::values.use_speed_limit.SetValue(true);
            Settings::values.speed_limit.SetValue(150);
        } else if (target_fps == 120) {
            Settings::values.frame_gen.SetValue(true);
            Settings::values.frame_gen_multiplier.SetValue(2);
            Settings::values.frame_gen_target_rate.SetValue(120);
        } else if (target_fps == 240) {
            Settings::values.frame_gen.SetValue(true);
            Settings::values.frame_gen_multiplier.SetValue(4);
            Settings::values.frame_gen_target_rate.SetValue(240);
        }
    }

    // Try to locate main NSO to extract exact build_id and .rodata/.data 16:9 float offsets
    std::string build_id_hex;
    std::vector<u32> patched_nso_offsets;
    const float target_aspect_val = Layout::AspectRatioWidthOverHeight(chosen_aspect);
    const u32 target_bits = std::bit_cast<u32>(target_aspect_val);
    const u32 default_bits = std::bit_cast<u32>(16.0f / 9.0f);
    const u32 default_bits_alt = default_bits - 1;

    FileSys::VirtualFile main_nso = nullptr;
    try {
        const FileSys::PatchManager pm{title_id, system.GetFileSystemController(), system.GetContentProvider()};
        FileSys::VirtualDir exefs = nullptr;
        const auto update_nca = system.GetContentProvider().GetEntry(
            FileSys::GetUpdateTitleID(title_id), FileSys::ContentRecordType::Program);
        if (update_nca && update_nca->GetExeFS()) {
            exefs = update_nca->GetExeFS();
        }
        if (!exefs) {
            const auto base_nca = system.GetContentProvider().GetEntry(
                title_id, FileSys::ContentRecordType::Program);
            if (base_nca && base_nca->GetExeFS()) {
                exefs = base_nca->GetExeFS();
            }
        }
        if (!exefs && !game_path.isEmpty()) {
            const auto vfile = Core::GetGameFileFromPath(system.GetFilesystem(), game_path.toStdString());
            if (vfile) {
                FileSys::NSP nsp(vfile, title_id);
                if (nsp.GetStatus() == Loader::ResultStatus::Success && nsp.GetExeFS() != nullptr) {
                    exefs = nsp.GetExeFS();
                } else {
                    FileSys::XCI xci(vfile, title_id);
                    if (xci.GetStatus() == Loader::ResultStatus::Success && xci.GetProgramNCA() && xci.GetProgramNCA()->GetExeFS()) {
                        exefs = xci.GetProgramNCA()->GetExeFS();
                    }
                }
            }
        }
        if (exefs) {
            exefs = pm.PatchExeFS(exefs);
            if (exefs) {
                main_nso = exefs->GetFile("main");
            }
        }
    } catch (const std::exception& e) {
        LOG_WARNING(Frontend, "ModManager: failed to read patched ExeFS main NSO: {}", e.what());
    }

    if (main_nso && main_nso->GetSize() >= sizeof(Loader::NSOHeader)) {
        Loader::NSOHeader nso_header{};
        if (main_nso->ReadObject(&nso_header) == sizeof(Loader::NSOHeader) &&
            nso_header.magic == Common::MakeMagic('N', 'S', 'O', '0')) {
            const auto bid_raw = Common::HexToString(nso_header.build_id);
            const auto last_nz = bid_raw.find_last_not_of('0');
            build_id_hex = (last_nz != std::string::npos) ? bid_raw.substr(0, last_nz + 1) : bid_raw.substr(0, 40);

            if (patch_3d && std::abs(target_aspect_val - (16.0f / 9.0f)) > 0.005f) {
                for (size_t seg_idx = 1; seg_idx <= 2 && seg_idx < nso_header.segments.size(); ++seg_idx) {
                    const u32 seg_size = nso_header.segments[seg_idx].size;
                    const u32 seg_loc = nso_header.segments[seg_idx].location;
                    if (seg_size < sizeof(u32) || seg_size > 128 * 1024 * 1024) {
                        continue;
                    }
                    std::vector<u8> seg_data(seg_size, 0);
                    if (nso_header.IsSegmentCompressed(seg_idx)) {
                        const u32 comp_size = nso_header.segments_compressed_size[seg_idx];
                        std::vector<u8> comp_buf(comp_size);
                        const size_t read_b = main_nso->Read(comp_buf.data(), comp_size, nso_header.segments[seg_idx].offset);
                        void(Common::Compression::DecompressDataLZ4(seg_data.data(), seg_size, comp_buf.data(), read_b));
                    } else {
                        main_nso->Read(seg_data.data(), seg_size, nso_header.segments[seg_idx].offset);
                    }
                    for (u32 pos = 0; pos + sizeof(u32) <= seg_size && patched_nso_offsets.size() < 64; pos += sizeof(u32)) {
                        u32 val = 0;
                        std::memcpy(&val, seg_data.data() + pos, sizeof(u32));
                        if (val == default_bits || val == default_bits_alt) {
                            patched_nso_offsets.push_back(seg_loc + pos);
                        }
                    }
                }
            }
        }
    }

    if (build_id_hex.empty() && system.IsPoweredOn() && system.GetApplicationProcessProgramID() == title_id) {
        const auto bid_raw = Common::HexToString(system.GetApplicationProcessBuildID());
        const auto last_nz = bid_raw.find_last_not_of('0');
        build_id_hex = (last_nz != std::string::npos) ? bid_raw.substr(0, last_nz + 1) : bid_raw.substr(0, 40);
    }
    if (build_id_hex.empty()) {
        build_id_hex = fmt::format("{:016X}000000000000000000000000", title_id);
    }

    // Create mod directory in load/<TitleID>/
    const QString tid_str = QStringLiteral("%1").arg(title_id, 16, 16, QLatin1Char('0')).toUpper();
    const QString load_dir = QString::fromStdString(Common::FS::PathToUTF8String(
        Common::FS::GetEdenPath(Common::FS::EdenPath::LoadDir)));
    const QString mod_folder_name = (target_fps > 0)
        ? QStringLiteral("STORM_AutoPatch_%1_%2FPS").arg(aspect_tag).arg(target_fps)
        : QStringLiteral("STORM_AutoPatch_%1").arg(aspect_tag);
    const QString mod_root = QDir(QDir(load_dir).filePath(tid_str)).filePath(mod_folder_name);
    const QString exefs_dir = QDir(mod_root).filePath(QStringLiteral("exefs"));
    QDir().mkpath(exefs_dir);

    const QString pchtxt_path = QDir(exefs_dir).filePath(QStringLiteral("%1.pchtxt").arg(QString::fromStdString(build_id_hex).toUpper()));
    {
        std::ofstream pf(pchtxt_path.toStdString(), std::ios::trunc);
        if (pf.is_open()) {
            pf << "@nsobid-" << build_id_hex << "\n\n";
            pf << "@flag print_values\n";
            pf << "@flag offset_shift 0x100\n\n";
            pf << "// Generated by STORM SWITCH 18.9.4 Universal Aspect Ratio and FPS Auto-Patcher\n";
            pf << fmt::format("// Target Aspect Ratio: {} ({:.5f}), Target FPS: {}\n",
                              aspect_tag.toStdString(), target_aspect_val, target_fps > 0 ? target_fps : 60);
            pf << "@enabled\n";
            const u8 b0 = static_cast<u8>(target_bits & 0xFF);
            const u8 b1 = static_cast<u8>((target_bits >> 8) & 0xFF);
            const u8 b2 = static_cast<u8>((target_bits >> 16) & 0xFF);
            const u8 b3 = static_cast<u8>((target_bits >> 24) & 0xFF);
            for (const u32 off : patched_nso_offsets) {
                pf << fmt::format("{:08X} {:02X}{:02X}{:02X}{:02X}\n", off, b0, b1, b2, b3);
            }
            pf << "@stop\n";
        }
    }

    // Ensure the new mod is enabled
    std::scoped_lock disabled_lock{Settings::disabled_addons_mutex};
    auto& disabled = Settings::values.disabled_addons[title_id];
    disabled.erase(std::remove(disabled.begin(), disabled.end(), mod_folder_name.toStdString()), disabled.end());

    RefreshModsList();
    SavePriorities();

    QMessageBox::information(
        this,
        StormLang(QStringLiteral("Авто-патч успешно создан и активирован"), QStringLiteral("Auto-patch generated and enabled")),
        tr("Создан и включён мод <b>%1</b>!<br><br>"
           "• <b>Формат экрана:</b> %2 (коэффициент W/H: %3)<br>"
           "• <b>Найдено и пропатчено констант 3D-камеры в NSO:</b> %4 (+ активен динамический перехват в реальном времени)<br>"
           "• <b>Режим FPS:</b> %5<br>"
           "• <b>Файл патча:</b> <code>%6</code>")
            .arg(mod_folder_name,
                 aspect_options[sel_aspect_idx].label,
                 QString::number(target_aspect_val, 'f', 4),
                 QString::number(patched_nso_offsets.size()),
                 fps_combo->currentText(),
                 pchtxt_path));
}

void ModManagerDialog::SetupCnxBuilderTab(QWidget* tab) {
    const auto& pal = StormTheme::GetThemePalette();
    auto* root_layout = new QVBoxLayout(tab);
    root_layout->setContentsMargins(14, 14, 14, 14);
    root_layout->setSpacing(12);

    auto* banner = new QLabel(
        StormLang(QStringLiteral("<b>Конструктор пакетов и автоустановщиков модов (CNX):</b><br>"), QStringLiteral("<b>CNX Mod and Installer Package Builder:</b><br>")) + QStringLiteral(
           "Создавайте готовые самораспаковывающиеся пакеты модов и LayeredFS-структуры для Atmosphere / STORM SWITCH "
           "с автоматическим масштабированием иконки 256×256, манифестом перезаписи при установке и сохранением JSON-профилей."),
        tab);
    banner->setWordWrap(true);
    banner->setStyleSheet(QStringLiteral(
        "background: %1; border: 1px solid %2; border-radius: 6px; padding: 10px; color: %3;").arg(ModRgbaCss(pal.accent, 26), pal.border, pal.textPrimary));
    root_layout->addWidget(banner);

    auto* mid_layout = new QHBoxLayout();
    mid_layout->setSpacing(16);

    auto* form_group = new QGroupBox(tr("Параметры пакета и метаданных NACP"), tab);
    form_group->setStyleSheet(QStringLiteral(
        "QGroupBox { border: 1px solid %1; border-radius: 8px; margin-top: 8px; padding-top: 10px; font-weight: bold; color: %2; }"
        "QLineEdit { background: %3; border: 1px solid %1; border-radius: 6px; padding: 6px 10px; color: %4; }").arg(pal.border, pal.accent, pal.inputBg, pal.textPrimary));
    auto* form = new QFormLayout(form_group);
    form->setSpacing(10);

    // Source directory
    auto* src_row = new QHBoxLayout();
    cnx_source_edit = new QLineEdit(form_group);
    cnx_source_edit->setPlaceholderText(tr("Выберите папку с файлами мода (romfs / exefs / cheats)..."));
    src_row->addWidget(cnx_source_edit, 1);
    auto* btn_browse_src = new QPushButton(StormLang(QStringLiteral("Обзор..."), QStringLiteral("Browse...")), form_group);
    btn_browse_src->setIcon(MakeModIcon(ModIconType::Folder, QColor(pal.textSecondary)));
    connect(btn_browse_src, &QPushButton::clicked, this, &ModManagerDialog::OnCnxBrowseSource);
    src_row->addWidget(btn_browse_src);
    form->addRow(tr("Папка исходников мода:"), src_row);

    // Title ID
    cnx_tid_edit = new QLineEdit(QStringLiteral("%1").arg(title_id, 16, 16, QLatin1Char('0')).toUpper(), form_group);
    cnx_tid_edit->setMaxLength(16);
    form->addRow(tr("Title ID игры (16 HEX):"), cnx_tid_edit);

    // Mod package name
    const QString default_pkg_name = game_name.isEmpty()
        ? QStringLiteral("STORM Mod Package")
        : QStringLiteral("%1 - Mod Pack").arg(game_name);
    cnx_name_edit = new QLineEdit(default_pkg_name, form_group);
    form->addRow(tr("Название пакета (NACP):"), cnx_name_edit);

    // Author & Version
    auto* meta_row = new QHBoxLayout();
    cnx_author_edit = new QLineEdit(QStringLiteral("STORM TEAM"), form_group);
    meta_row->addWidget(cnx_author_edit, 2);
    auto* ver_lbl = new QLabel(tr("Версия:"), form_group);
    meta_row->addWidget(ver_lbl);
    cnx_version_edit = new QLineEdit(QStringLiteral("1.0.0"), form_group);
    meta_row->addWidget(cnx_version_edit, 1);
    form->addRow(tr("Автор / Издатель:"), meta_row);

    // Icon path
    auto* icon_row = new QHBoxLayout();
    cnx_icon_edit = new QLineEdit(form_group);
    cnx_icon_edit->setPlaceholderText(tr("Необязательно: PNG/JPG иконка (авто-конвертация в 256×256 JPG)"));
    icon_row->addWidget(cnx_icon_edit, 1);
    auto* btn_browse_icon = new QPushButton(StormLang(QStringLiteral("Иконка..."), QStringLiteral("Icon...")), form_group);
    btn_browse_icon->setIcon(MakeModIcon(ModIconType::Folder, QColor(pal.textSecondary)));
    connect(btn_browse_icon, &QPushButton::clicked, this, &ModManagerDialog::OnCnxBrowseIcon);
    icon_row->addWidget(btn_browse_icon);
    form->addRow(tr("Обложка пакета (256×256):"), icon_row);

    // Checkboxes (CNX v2.9 Overwrite-on-install & Direct SDMC deployment)
    cnx_overwrite_chk = new QCheckBox(tr("Разрешить перезапись существующих файлов при установке (CNX 2.9 Overwrite)"), form_group);
    cnx_overwrite_chk->setChecked(true);
    form->addRow(QString{}, cnx_overwrite_chk);

    cnx_deploy_sdmc_chk = new QCheckBox(tr("Автоматически развернуть в load/<TitleID>/ и sdmc/atmosphere/contents/<TitleID>/"), form_group);
    cnx_deploy_sdmc_chk->setChecked(true);
    form->addRow(QString{}, cnx_deploy_sdmc_chk);

    mid_layout->addWidget(form_group, 3);

    // Right side: 256x256 Icon Preview & JSON Profile buttons
    auto* right_col = new QVBoxLayout();
    right_col->setSpacing(10);

    cnx_icon_preview = new QLabel(tr("Предпросмотр\nиконки\n256×256"), tab);
    cnx_icon_preview->setFixedSize(160, 160);
    cnx_icon_preview->setAlignment(Qt::AlignCenter);
    cnx_icon_preview->setStyleSheet(QStringLiteral(
        "background: %1; border: 2px dashed %2; border-radius: 10px; color: %3; font-weight: bold;").arg(pal.inputBg, pal.border, pal.textPrimary));
    right_col->addWidget(cnx_icon_preview, 0, Qt::AlignHCenter);

    auto* btn_save_cfg = new QPushButton(StormLang(QStringLiteral("Сохранить профиль (.json)"), QStringLiteral("Save Profile (.json)")), tab);
    btn_save_cfg->setIcon(MakeModIcon(ModIconType::Check, QColor(pal.textSecondary)));
    connect(btn_save_cfg, &QPushButton::clicked, this, &ModManagerDialog::OnCnxSaveConfig);
    right_col->addWidget(btn_save_cfg);

    auto* btn_load_cfg = new QPushButton(StormLang(QStringLiteral("Загрузить профиль (.json)"), QStringLiteral("Load Profile (.json)")), tab);
    btn_load_cfg->setIcon(MakeModIcon(ModIconType::Folder, QColor(pal.textSecondary)));
    connect(btn_load_cfg, &QPushButton::clicked, this, &ModManagerDialog::OnCnxLoadConfig);
    right_col->addWidget(btn_load_cfg);

    right_col->addStretch(1);
    mid_layout->addLayout(right_col, 1);

    root_layout->addLayout(mid_layout);

    // Build action row
    auto* build_row = new QHBoxLayout();
    cnx_status_lbl = new QLabel(tr("Готов к сборке пакета автоустановщика."), tab);
    cnx_status_lbl->setStyleSheet(QStringLiteral("color: %1; font-weight: bold;").arg(pal.textPrimary));
    build_row->addWidget(cnx_status_lbl, 1);

    btn_build = new QPushButton(StormLang(QStringLiteral("Собрать автоустановщик и установить мод"), QStringLiteral("Build Installer and Enable Mod")), tab);
    const QString build_fg = StormTheme::ContrastTextForHex(pal.accent);
    btn_build->setIcon(MakeModIcon(ModIconType::Zip, QColor(build_fg)));
    StormDesign::ApplyDynamicProperty(btn_build, "stormVariant", QStringLiteral("primary"));
    connect(btn_build, &QPushButton::clicked, this, &ModManagerDialog::OnCnxBuildInstaller);
    build_row->addWidget(btn_build);

    root_layout->addLayout(build_row);
    root_layout->addStretch(1);
}

void ModManagerDialog::OnCnxBrowseSource() {
    const QString dir = QFileDialog::getExistingDirectory(this, tr("Выберите папку с файлами мода"));
    if (!dir.isEmpty()) {
        cnx_source_edit->setText(dir);
        if (cnx_name_edit->text().isEmpty() || cnx_name_edit->text().endsWith(QStringLiteral("- Mod Pack"))) {
            cnx_name_edit->setText(QFileInfo(dir).fileName());
        }
    }
}

void ModManagerDialog::OnCnxBrowseIcon() {
    const QString file = QFileDialog::getOpenFileName(
        this, tr("Выберите изображение иконки"), {},
        tr("Изображения (*.png *.jpg *.jpeg *.bmp *.webp)"));
    if (file.isEmpty()) {
        return;
    }
    cnx_icon_edit->setText(file);
    QImage img(file);
    if (!img.isNull()) {
        QImage scaled = img.scaled(256, 256, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
        if (scaled.width() > 256 || scaled.height() > 256) {
            scaled = scaled.copy((scaled.width() - 256) / 2, (scaled.height() - 256) / 2, 256, 256);
        }
        cnx_icon_preview->setPixmap(QPixmap::fromImage(scaled.scaled(152, 152, Qt::KeepAspectRatio, Qt::SmoothTransformation)));
    }
}

void ModManagerDialog::OnCnxSaveConfig() {
    const QString path = QFileDialog::getSaveFileName(
        this, tr("Сохранить профиль конструктора CNX"),
        QStringLiteral("cnx_mod_profile.json"), tr("JSON Profile (*.json)"));
    if (path.isEmpty()) {
        return;
    }
    nlohmann::json j;
    j["source_dir"] = cnx_source_edit->text().toStdString();
    j["title_id"] = cnx_tid_edit->text().trimmed().toUpper().toStdString();
    j["name"] = cnx_name_edit->text().trimmed().toStdString();
    j["author"] = cnx_author_edit->text().trimmed().toStdString();
    j["version"] = cnx_version_edit->text().trimmed().toStdString();
    j["icon_path"] = cnx_icon_edit->text().trimmed().toStdString();
    j["overwrite"] = cnx_overwrite_chk->isChecked();
    j["deploy_sdmc"] = cnx_deploy_sdmc_chk->isChecked();

    std::ofstream out(path.toStdString(), std::ios::trunc);
    if (out.is_open()) {
        out << j.dump(4);
        cnx_status_lbl->setText(StormLang(QStringLiteral("Профиль успешно сохранён: %1").arg(QFileInfo(path).fileName()), QStringLiteral("Profile saved: %1").arg(QFileInfo(path).fileName())));
        const auto pal = StormTheme::GetThemePalette();
        cnx_status_lbl->setStyleSheet(QStringLiteral("color: %1; font-weight: bold;").arg(pal.is_light ? QStringLiteral("#047857") : QStringLiteral("#34D399")));
    }
}

void ModManagerDialog::OnCnxLoadConfig() {
    const QString path = QFileDialog::getOpenFileName(
        this, tr("Загрузить профиль конструктора CNX"), {}, tr("JSON Profile (*.json)"));
    if (path.isEmpty()) {
        return;
    }
    try {
        std::ifstream in(path.toStdString());
        if (!in.is_open()) return;
        nlohmann::json j = nlohmann::json::parse(in);
        if (j.contains("source_dir")) cnx_source_edit->setText(QString::fromStdString(j["source_dir"].get<std::string>()));
        if (j.contains("title_id")) cnx_tid_edit->setText(QString::fromStdString(j["title_id"].get<std::string>()));
        if (j.contains("name")) cnx_name_edit->setText(QString::fromStdString(j["name"].get<std::string>()));
        if (j.contains("author")) cnx_author_edit->setText(QString::fromStdString(j["author"].get<std::string>()));
        if (j.contains("version")) cnx_version_edit->setText(StormFormat::CleanVersion(QString::fromStdString(j["version"].get<std::string>())));
        if (j.contains("icon_path")) {
            const QString ic = QString::fromStdString(j["icon_path"].get<std::string>());
            cnx_icon_edit->setText(ic);
            if (QFile::exists(ic)) {
                QImage img(ic);
                if (!img.isNull()) {
                    cnx_icon_preview->setPixmap(QPixmap::fromImage(img.scaled(152, 152, Qt::KeepAspectRatio, Qt::SmoothTransformation)));
                }
            }
        }
        if (j.contains("overwrite")) cnx_overwrite_chk->setChecked(j["overwrite"].get<bool>());
        if (j.contains("deploy_sdmc")) cnx_deploy_sdmc_chk->setChecked(j["deploy_sdmc"].get<bool>());
        cnx_status_lbl->setText(StormLang(QStringLiteral("Профиль загружен: %1").arg(QFileInfo(path).fileName()), QStringLiteral("Profile loaded: %1").arg(QFileInfo(path).fileName())));
        cnx_status_lbl->setStyleSheet(QStringLiteral("color: %1; font-weight: bold;").arg(StormTheme::GetThemePalette().accent));
    } catch (const std::exception& e) {
        LOG_WARNING(Frontend, "ModManager: failed to load CNX JSON profile '{}': {}",
                    path.toStdString(), e.what());
        QMessageBox::warning(this, tr("Ошибка"), tr("Не удалось прочитать JSON-профиль."));
    }
}

void ModManagerDialog::OnCnxBuildInstaller() {
    const QString src_path = cnx_source_edit->text().trimmed();
    if (src_path.isEmpty() || !QDir(src_path).exists()) {
        QMessageBox::warning(this, StormLang(QStringLiteral("Конструктор CNX"), QStringLiteral("CNX Builder")),
                             StormLang(QStringLiteral("Укажите существующую папку с файлами мода!"), QStringLiteral("Select an existing mod folder!")));
        return;
    }

    QString tid_hex = cnx_tid_edit->text().trimmed().toUpper();
    static const QRegularExpression hex16_re(QStringLiteral("^[0-9A-F]{16}$"));
    if (!hex16_re.match(tid_hex).hasMatch()) {
        QMessageBox::warning(this, StormLang(QStringLiteral("Конструктор CNX"), QStringLiteral("CNX Builder")),
                             StormLang(QStringLiteral("Title ID должен состоять ровно из 16 HEX-символов."), QStringLiteral("Title ID must be 16 HEX characters.")));
        return;
    }

    QString pkg_name = cnx_name_edit->text().trimmed();
    if (pkg_name.isEmpty()) {
        pkg_name = QFileInfo(src_path).fileName();
    }
    QString safe_folder_name = pkg_name;
    safe_folder_name.replace(QRegularExpression(QStringLiteral("[\\/:*?\"<>|]")), QStringLiteral("_"));

    const QString author = cnx_author_edit->text().trimmed();
    const QString version = StormFormat::CleanVersion(cnx_version_edit->text().trimmed());
    cnx_version_edit->setText(version);
    const bool allow_overwrite = cnx_overwrite_chk->isChecked();
    const bool deploy_sdmc = cnx_deploy_sdmc_chk->isChecked();
    const QString icon_src = cnx_icon_edit->text().trimmed();

    const QString load_root = QString::fromStdString(Common::FS::PathToUTF8String(
        Common::FS::GetEdenPath(Common::FS::EdenPath::LoadDir)));
    const QString target_mod_dir = QDir(QDir(load_root).filePath(tid_hex)).filePath(safe_folder_name);
    const QString sdmc_root = QString::fromStdString(Common::FS::PathToUTF8String(
        Common::FS::GetEdenPath(Common::FS::EdenPath::SDMCDir)));

    if (btn_build) {
        btn_build->setEnabled(false);
    }
    if (cnx_progress_bar) {
        cnx_progress_bar->setVisible(true);
        cnx_progress_bar->setRange(0, 0);
    }
    cnx_status_lbl->setText(StormLang(
        QStringLiteral("Сборка пакета CNX в фоновом режиме..."),
        QStringLiteral("Building CNX package in background...")
    ));
    cnx_status_lbl->setStyleSheet(QStringLiteral("color: %1; font-weight: bold;").arg(StormTheme::GetThemePalette().accent));

    const u64 cur_title_id = title_id;

    if (cnx_build_thread.joinable()) {
        cnx_build_thread.request_stop();
        cnx_build_thread.join();
    }

    // A-13: owned jthread with stop_token + QPointer instead of detached thread capturing raw `this`.
    QPointer<ModManagerDialog> safe_this(this);
    cnx_build_thread = std::jthread(
        [safe_this, cur_title_id, src_path, tid_hex, pkg_name, safe_folder_name, author, version,
         allow_overwrite, deploy_sdmc, icon_src, target_mod_dir, sdmc_root](std::stop_token stoken) {
#ifdef _WIN32
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
#endif
        if (stoken.stop_requested()) {
            return;
        }
        QDir().mkpath(target_mod_dir);
        QDir src_dir(src_path);
        const bool has_layered_subdirs =
            src_dir.exists(QStringLiteral("romfs")) ||
            src_dir.exists(QStringLiteral("romfslite")) ||
            src_dir.exists(QStringLiteral("exefs")) ||
            src_dir.exists(QStringLiteral("cheats"));

        int copied_files = 0;
        QDirIterator it(src_path, QDir::Files | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            if (stoken.stop_requested()) {
                return;
            }
            const QString file_full = it.next();
            const QString rel = src_dir.relativeFilePath(file_full);
            const QString dst_full = has_layered_subdirs
                ? QDir(target_mod_dir).filePath(rel)
                : QDir(QDir(target_mod_dir).filePath(QStringLiteral("romfs"))).filePath(rel);
            QDir().mkpath(QFileInfo(dst_full).absolutePath());
            if (QFile::exists(dst_full)) {
                if (!allow_overwrite) continue;
                QFile::remove(dst_full);
            }
            if (QFile::copy(file_full, dst_full)) {
                ++copied_files;
            }
        }

        if (deploy_sdmc && has_layered_subdirs) {
            const QString atmo_dir = QDir(sdmc_root).filePath(QStringLiteral("atmosphere/contents/%1").arg(tid_hex));
            QDir().mkpath(atmo_dir);
            QDirIterator it2(src_path, QDir::Files | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
            while (it2.hasNext()) {
                if (stoken.stop_requested()) {
                    return;
                }
                const QString file_full = it2.next();
                const QString rel = src_dir.relativeFilePath(file_full);
                const QString dst_full = QDir(atmo_dir).filePath(rel);
                QDir().mkpath(QFileInfo(dst_full).absolutePath());
                if (QFile::exists(dst_full) && allow_overwrite) {
                    QFile::remove(dst_full);
                }
                QFile::copy(file_full, dst_full);
            }
        }

        if (stoken.stop_requested()) {
            return;
        }

        if (!icon_src.isEmpty() && QFile::exists(icon_src)) {
            QImage img(icon_src);
            if (!img.isNull()) {
                QImage scaled = img.scaled(256, 256, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
                if (scaled.width() > 256 || scaled.height() > 256) {
                    scaled = scaled.copy((scaled.width() - 256) / 2, (scaled.height() - 256) / 2, 256, 256);
                }
                scaled.save(QDir(target_mod_dir).filePath(QStringLiteral("icon_256x256.jpg")), "JPG", 92);
            }
        }

        nlohmann::json manifest;
        manifest["generator"] = "STORM SWITCH 18.9.4 CNX Auto-Installer Builder";
        manifest["cnx_spec_version"] = "3.0";
        manifest["title_id"] = tid_hex.toStdString();
        manifest["name"] = pkg_name.toStdString();
        manifest["author"] = author.toStdString();
        manifest["version"] = version.toStdString();
        manifest["overwrite_on_install"] = allow_overwrite;
        manifest["files_installed"] = copied_files;

        {
            std::ofstream mf(QDir(target_mod_dir).filePath(QStringLiteral("cnx_installer_manifest.json")).toStdString(), std::ios::trunc);
            if (mf.is_open()) {
                mf << manifest.dump(4);
            }
        }

        if (stoken.stop_requested() || !safe_this) {
            return;
        }

        QMetaObject::invokeMethod(
            safe_this.data(),
            [safe_this, cur_title_id, safe_folder_name, tid_hex, copied_files, target_mod_dir,
             author, version, allow_overwrite]() {
                if (!safe_this) {
                    return;
                }
                if (safe_this->btn_build) {
                    safe_this->btn_build->setEnabled(true);
                }
                if (safe_this->cnx_progress_bar) {
                    safe_this->cnx_progress_bar->setVisible(false);
                }
                {
                    std::scoped_lock disabled_lock{Settings::disabled_addons_mutex};
                    auto& disabled = Settings::values.disabled_addons[cur_title_id];
                    disabled.erase(std::remove(disabled.begin(), disabled.end(),
                                               safe_folder_name.toStdString()),
                                   disabled.end());
                }

                safe_this->RefreshModsList();
                safe_this->SavePriorities();

                safe_this->cnx_status_lbl->setText(StormLang(
                    QStringLiteral("Пакет «%1» собран и установлен (%2 файлов)!").arg(safe_folder_name).arg(copied_files),
                    QStringLiteral("Package \"%1\" built and installed (%2 files)!").arg(safe_folder_name).arg(copied_files)
                ));
                const auto pal = StormTheme::GetThemePalette();
                safe_this->cnx_status_lbl->setStyleSheet(QStringLiteral("color: %1; font-weight: bold;").arg(pal.is_light ? QStringLiteral("#047857") : QStringLiteral("#34D399")));

                QMessageBox::information(
                    safe_this.data(),
                    StormLang(QStringLiteral("Автоустановщик CNX успешно собран"), QStringLiteral("CNX Installer Built")),
                    StormLang(
                        QStringLiteral("Пакет мода <b>%1</b> успешно упакован и активирован!<br><br>"
                                       "• <b>Title ID:</b> <code>%2</code><br>"
                                       "• <b>Автор:</b> %3 | <b>Версия:</b> %4<br>"
                                       "• <b>Скопировано файлов:</b> %5 (Перезапись: %6)<br>"
                                       "• <b>Путь установки:</b> <code>%7</code>")
                            .arg(safe_folder_name,
                                 tid_hex,
                                 author,
                                 version,
                                 QString::number(copied_files),
                                 allow_overwrite ? StormLang(QStringLiteral("Вкл"), QStringLiteral("On")) : StormLang(QStringLiteral("Выкл"), QStringLiteral("Off")),
                                 target_mod_dir),
                        QStringLiteral("Mod package <b>%1</b> packaged and enabled!<br><br>"
                                       "• <b>Title ID:</b> <code>%2</code><br>"
                                       "• <b>Author:</b> %3 | <b>Version:</b> %4<br>"
                                       "• <b>Files copied:</b> %5 (Overwrite: %6)<br>"
                                       "• <b>Install path:</b> <code>%7</code>")
                            .arg(safe_folder_name,
                                 tid_hex,
                                 author,
                                 version,
                                 QString::number(copied_files),
                                 allow_overwrite ? StormLang(QStringLiteral("Вкл"), QStringLiteral("On")) : StormLang(QStringLiteral("Выкл"), QStringLiteral("Off")),
                                 target_mod_dir)
                    ));
            },
            Qt::QueuedConnection);
    });
}
