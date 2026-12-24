// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "storm_switch/configuration/configure_per_game_cheats.h"
#include "storm_switch/common/storm_network_manager.h"
#include "storm_switch/common/storm_theme.h"

#include <algorithm>
#include <filesystem>
#include <functional>
#include <fmt/format.h>

#include <QApplication>
#include <QDesktopServices>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QPushButton>
#include <QRegularExpression>
#include <QSet>
#include <QStackedWidget>
#include <QTextEdit>
#include <QTextStream>
#include <QTimer>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QUrl>
#include <QVBoxLayout>

#include "common/cheat_bundle.h"
#include "common/fs/fs.h"
#include "common/fs/path_util.h"
#include "common/hex_util.h"
#include "common/logging.h"
#include "common/settings.h"
#include "common/string_util.h"
#include "core/core.h"
#include "core/file_sys/patch_manager.h"
#include "core/file_sys/content_archive.h"
#include "core/file_sys/vfs/vfs.h"
#include "core/loader/loader.h"
#include "core/memory/cheat_engine.h"
#include "storm_switch/common/storm_design_engine.h"
#include "storm_switch/common/storm_lang.h"
#include "storm_switch/common/storm_theme.h"

namespace {

enum class CheatIconType {
    Search,
    Download,
    Plus,
    Folder,
    Check,
    Cross,
    Lightning,
};

QIcon MakeCheatIcon(CheatIconType type, const QColor& color, int size = 16) {
    QPixmap pix(size, size);
    pix.fill(Qt::transparent);
    QPainter p(&pix);
    p.setRenderHint(QPainter::Antialiasing, true);
    QPen pen(color, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);

    switch (type) {
    case CheatIconType::Search:
        p.drawEllipse(QPointF(6.5, 6.5), 4.0, 4.0);
        p.drawLine(QPointF(9.5, 9.5), QPointF(13.5, 13.5));
        break;
    case CheatIconType::Download:
        p.drawLine(QPointF(8.0, 2.5), QPointF(8.0, 10.5));
        p.drawLine(QPointF(4.5, 7.5), QPointF(8.0, 10.5));
        p.drawLine(QPointF(11.5, 7.5), QPointF(8.0, 10.5));
        p.drawLine(QPointF(3.0, 13.5), QPointF(13.0, 13.5));
        break;
    case CheatIconType::Plus:
        p.drawLine(QPointF(8.0, 3.0), QPointF(8.0, 13.0));
        p.drawLine(QPointF(3.0, 8.0), QPointF(13.0, 8.0));
        break;
    case CheatIconType::Folder: {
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
    case CheatIconType::Check:
        p.drawLine(QPointF(3.0, 8.0), QPointF(6.5, 11.5));
        p.drawLine(QPointF(6.5, 11.5), QPointF(13.0, 4.5));
        break;
    case CheatIconType::Cross:
        p.drawLine(QPointF(4.0, 4.0), QPointF(12.0, 12.0));
        p.drawLine(QPointF(12.0, 4.0), QPointF(4.0, 12.0));
        break;
    case CheatIconType::Lightning: {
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
    }
    return QIcon(pix);
}

bool IsBogusCheatText(const QString& content) {
    return content.contains(QStringLiteral("52800001")) &&
           content.contains(QStringLiteral("5280270F")) &&
           (content.contains(QStringLiteral("Infinite Health")) || content.contains(QStringLiteral("Бесконечное здоровье")));
}

} // namespace

ConfigurePerGameCheats::ConfigurePerGameCheats(Core::System& system_, u64 title_id_, const QString& file_name_, QWidget* parent)
    : QWidget(parent), system(system_), title_id(title_id_), file_name(file_name_) {

    if (system.IsPoweredOn() && system.GetApplicationProcessProgramID() == title_id) {
        build_id = system.GetApplicationProcessBuildID();
        build_id_str = QString::fromStdString(Common::HexToString(build_id)).left(16).toUpper();
    } else {
        // Resolve active Build ID (including installed Updates via PatchExeFS) offline from ROM first.
        if (!file_name.isEmpty()) {
            const auto vfs_file = system.GetFilesystem()->OpenFile(
                file_name.toStdString(), FileSys::OpenMode::Read);
            if (vfs_file) {
                if (auto loader = Loader::GetLoader(system, vfs_file); loader) {
                    if (auto nca = loader->GetNCA(); nca) {
                        if (auto nso_exefs = nca->GetExeFS(); nso_exefs) {
                            FileSys::PatchManager pm{title_id, system.GetFileSystemController(),
                                                     system.GetContentProvider()};
                            auto patched_exefs = pm.PatchExeFS(nso_exefs);
                            if (patched_exefs) {
                                nso_exefs = std::move(patched_exefs);
                            }
                            if (auto main_nso = nso_exefs->GetFile("main");
                                main_nso && main_nso->GetSize() >= 0x60) {
                                std::array<u8, 4> magic{};
                                std::array<u8, 16> raw_bid{};
                                if (main_nso->ReadBytes(magic.data(), 4, 0) == 4 &&
                                    std::memcmp(magic.data(), "NSO0", 4) == 0 &&
                                    main_nso->ReadBytes(raw_bid.data(), 16, 0x40) == 16) {
                                    build_id_str = QString::fromStdString(Common::HexToString(raw_bid))
                                                       .left(16)
                                                       .toUpper();
                                }
                            }
                        }
                    }
                }
            }
        }
        if (build_id_str.isEmpty()) {
            const auto fallback_dir = GetCheatsDirectoryPath();
            QDir fdir(fallback_dir);
            const auto files = fdir.entryList(QStringList() << QStringLiteral("*.txt"), QDir::Files);
            for (const auto& fname : files) {
                QString base = fname.left(fname.lastIndexOf(QLatin1Char('.'))).trimmed().toUpper();
                if (base.length() == 16 && !base.startsWith(QStringLiteral("CHEAT"))) {
                    build_id_str = base;
                    break;
                }
            }
        }
    }

    const auto pal = StormTheme::GetThemePalette();

    auto* main_layout = new QVBoxLayout(this);
    main_layout->setContentsMargins(0, 0, 0, 0);
    main_layout->setSpacing(8);

    // 1. Compact toolbar
    auto* toolbar_layout = new QHBoxLayout();
    toolbar_layout->setSpacing(6);

    search_field = new QLineEdit(this);
    search_field->setPlaceholderText(StormLang(
        QStringLiteral("Поиск по названию чита..."),
        QStringLiteral("Search cheat name...")
    ));
    search_field->setClearButtonEnabled(true);
    search_field->setStyleSheet(QStringLiteral(
        "QLineEdit {"
        "  background-color: %1;"
        "  border: 1px solid %2;"
        "  border-radius: 6px;"
        "  padding: 6px 10px;"
        "  color: %3;"
        "  font-size: 9.5pt;"
        "  min-height: 28px;"
        "}"
        "QLineEdit:focus {"
        "  border: 1px solid %4;"
        "  background-color: %5;"
        "}"
    ).arg(pal.inputBg, pal.border, pal.textPrimary, pal.accent, pal.surface));
    toolbar_layout->addWidget(search_field, 1);

    download_button = new QPushButton(StormLang(QStringLiteral("Скачать читы"), QStringLiteral("Download Cheats")), this);
    download_button->setIcon(MakeCheatIcon(CheatIconType::Download, QColor(StormTheme::ContrastTextForHex(pal.accent))));
    download_button->setToolTip(StormLang(
        QStringLiteral("Скачать проверенные чит-коды из онлайн-баз Atmosphere"),
        QStringLiteral("Download verified cheats from Atmosphere online databases")
    ));
    StormDesign::ApplyDynamicProperty(download_button, "stormVariant", QStringLiteral("primary"));
    toolbar_layout->addWidget(download_button);

    add_button = new QPushButton(StormLang(QStringLiteral("Добавить чит"), QStringLiteral("Add Custom Cheat")), this);
    add_button->setIcon(MakeCheatIcon(CheatIconType::Plus, QColor(pal.textPrimary)));
    add_button->setToolTip(StormLang(
        QStringLiteral("Добавить собственный чит-код в формате Atmosphere"),
        QStringLiteral("Add custom Atmosphere cheat code")
    ));
    StormDesign::ApplyDynamicProperty(add_button, "stormVariant", QStringLiteral("secondary"));
    toolbar_layout->addWidget(add_button);

    open_folder_button = new QPushButton(StormLang(QStringLiteral("Открыть папку"), QStringLiteral("Open Folder")), this);
    open_folder_button->setIcon(MakeCheatIcon(CheatIconType::Folder, QColor(pal.textSecondary)));
    open_folder_button->setToolTip(StormLang(
        QStringLiteral("Открыть папку читов игры в проводнике"),
        QStringLiteral("Open cheats folder in file explorer")
    ));
    StormDesign::ApplyDynamicProperty(open_folder_button, "stormVariant", QStringLiteral("secondary"));
    toolbar_layout->addWidget(open_folder_button);

    main_layout->addLayout(toolbar_layout);

    // 2. 3-column QTreeWidget (34 px rows, styled Aurora checkboxes, unclipped status column minWidth 156 px)
    tree_widget = new QTreeWidget(this);
    tree_widget->setHeaderLabels({
        StormLangStorm11(QStringLiteral("НАЗВАНИЕ ЧИТ-КОДА"), QStringLiteral("CHEAT NAME"), QStringLiteral("CHEAT-NAME"), QStringLiteral("NOM DU CODE DE TRICHE"), QStringLiteral("作弊码名称"), QStringLiteral("치트 코드 이름"), QStringLiteral("チートコード名"), QStringLiteral("NOMBRE DEL TRUCO"), QStringLiteral("NOME DEL TRUCCO"), QStringLiteral("NOME DA TRAPAÇA"), QStringLiteral("चीट कोड का नाम")),
        StormLangStorm11(QStringLiteral("СТАТУС"), QStringLiteral("STATUS"), QStringLiteral("STATUS"), QStringLiteral("STATUT"), QStringLiteral("状态"), QStringLiteral("상태"), QStringLiteral("ステータス"), QStringLiteral("ESTADO"), QStringLiteral("STATO"), QStringLiteral("STATUS"), QStringLiteral("स्थिति")),
        StormLangStorm11(QStringLiteral("ВЕРСИЯ (BUILD ID)"), QStringLiteral("VERSION (BUILD ID)"), QStringLiteral("VERSION (BUILD-ID)"), QStringLiteral("VERSION (BUILD ID)"), QStringLiteral("版本 (BUILD ID)"), QStringLiteral("버전 (빌드 ID)"), QStringLiteral("バージョン (BUILD ID)"), QStringLiteral("VERSIÓN (BUILD ID)"), QStringLiteral("VERSIONE (BUILD ID)"), QStringLiteral("VERSÃO (BUILD ID)"), QStringLiteral("संस्करण (बिल्ड आईडी)"))
    });

    tree_widget->header()->setDefaultAlignment(Qt::AlignCenter);
    tree_widget->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    tree_widget->header()->setSectionResizeMode(1, QHeaderView::Fixed);
    tree_widget->header()->resizeSection(1, 160);
    tree_widget->header()->setSectionResizeMode(2, QHeaderView::Fixed);
    tree_widget->header()->resizeSection(2, 210);
    tree_widget->setAlternatingRowColors(true);
    tree_widget->setRootIsDecorated(false);

    tree_widget->setStyleSheet(QStringLiteral(
        "QTreeWidget::item {"
        "  height: 34px;"
        "  padding: 2px 8px;"
        "  border-bottom: 1px solid %1;"
        "}"
        "QTreeWidget::item:hover {"
        "  background-color: %2;"
        "}"
        "QTreeWidget::item:selected {"
        "  background-color: %3;"
        "  color: %4;"
        "}"
    ).arg(pal.border, pal.itemHover, pal.accent, StormTheme::ContrastTextForHex(pal.accent)));
    // Use a stretched QStackedWidget so empty state fills the entire data area with zero bottom gap.
    list_stack = new QStackedWidget(this);
    list_stack->addWidget(tree_widget);

    empty_overlay_label = new QLabel(list_stack);
    empty_overlay_label->setAlignment(Qt::AlignCenter);
    empty_overlay_label->setWordWrap(true);
    empty_overlay_label->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    empty_overlay_label->setStyleSheet(QStringLiteral(
        "background-color: %1; border: 1px solid %2; border-radius: 8px; "
        "color: %3; font-size: 10.5pt; padding: 32px;"
    ).arg(pal.card, pal.border, pal.textSecondary));
    empty_overlay_label->setText(StormLang(
        QStringLiteral("Чит-коды для этой версии игры не найдены.\nНажмите «Скачать читы» для автоматической загрузки или добавьте собственный чит-код."),
        QStringLiteral("No cheat codes found for this game version.\nClick \"Download Cheats\" or add custom cheat code.")
    ));
    list_stack->addWidget(empty_overlay_label);
    main_layout->addWidget(list_stack, 1);

    // 3. Selection bottom bar
    auto* bottom_layout = new QHBoxLayout();
    bottom_layout->setSpacing(8);

    select_all_button = new QPushButton(StormLang(QStringLiteral("Включить все"), QStringLiteral("Enable All")), this);
    select_all_button->setIcon(MakeCheatIcon(CheatIconType::Check, QColor(pal.accent)));
    StormDesign::ApplyDynamicProperty(select_all_button, "stormVariant", QStringLiteral("secondary"));
    bottom_layout->addWidget(select_all_button);

    deselect_all_button = new QPushButton(StormLang(QStringLiteral("Отключить все"), QStringLiteral("Disable All")), this);
    deselect_all_button->setIcon(MakeCheatIcon(CheatIconType::Cross, QColor(pal.textSecondary)));
    StormDesign::ApplyDynamicProperty(deselect_all_button, "stormVariant", QStringLiteral("secondary"));
    bottom_layout->addWidget(deselect_all_button);

    filter_enabled_btn = new QPushButton(StormLang(QStringLiteral("Только включённые"), QStringLiteral("Only Enabled")), this);
    filter_enabled_btn->setCheckable(true);
    filter_enabled_btn->setIcon(MakeCheatIcon(CheatIconType::Lightning, QColor(pal.accent)));
    StormDesign::ApplyDynamicProperty(filter_enabled_btn, "stormVariant", QStringLiteral("chip"));
    bottom_layout->addWidget(filter_enabled_btn);

    connect(filter_enabled_btn, &QPushButton::toggled, this, [this](bool only_enabled) {
        const auto cur_pal = StormTheme::GetThemePalette();
        filter_enabled_btn->setIcon(MakeCheatIcon(
            CheatIconType::Lightning,
            QColor(only_enabled ? StormTheme::ContrastTextForHex(cur_pal.accent) : cur_pal.accent)));
        if (!tree_widget) return;
        for (int i = 0; i < tree_widget->topLevelItemCount(); ++i) {
            if (auto* it = tree_widget->topLevelItem(i)) {
                it->setHidden(only_enabled && it->checkState(0) != Qt::Checked);
            }
        }
    });

    bottom_layout->addStretch(1);

    status_label = new QLabel(this);
    status_label->setStyleSheet(QStringLiteral("color: %1; font-size: 9pt;").arg(pal.textSecondary));
    bottom_layout->addWidget(status_label);

    main_layout->addLayout(bottom_layout);

    // Connections
    connect(tree_widget, &QTreeWidget::itemChanged, this, &ConfigurePerGameCheats::OnItemChanged);
    connect(tree_widget, &QTreeWidget::itemDoubleClicked, this, [](QTreeWidgetItem* item, int) {
        if (!item) return;
        item->setCheckState(0, item->checkState(0) == Qt::Checked ? Qt::Unchecked : Qt::Checked);
    });
    connect(download_button, &QPushButton::clicked, this, &ConfigurePerGameCheats::OnDownloadOnlineCheats);
    connect(add_button, &QPushButton::clicked, this, &ConfigurePerGameCheats::OnAddCustomCheat);
    connect(open_folder_button, &QPushButton::clicked, this, &ConfigurePerGameCheats::OnOpenCheatsFolder);
    connect(select_all_button, &QPushButton::clicked, this, &ConfigurePerGameCheats::OnSelectAll);
    connect(deselect_all_button, &QPushButton::clicked, this, &ConfigurePerGameCheats::OnDeselectAll);
    connect(search_field, &QLineEdit::textChanged, this, &ConfigurePerGameCheats::OnFilterTextChanged);

    LoadCheats();
}

ConfigurePerGameCheats::~ConfigurePerGameCheats() {
    if (active_download_job) {
        delete active_download_job.data();
        active_download_job = nullptr;
    }
}

void ConfigurePerGameCheats::RetranslateUI() {}

int ConfigurePerGameCheats::GetActiveCheatsCount() const {
    int count = 0;
    for (const auto& ci : cheat_items) {
        if (ci.enabled) ++count;
    }
    return count;
}

QString ConfigurePerGameCheats::GetGameTitle() const {
    QString title;
    if (system.IsPoweredOn() && system.GetApplicationProcessProgramID() == title_id) {
        // Can be resolved dynamically if powered on
    }
    if (title.isEmpty() && !file_name.isEmpty()) {
        const auto vfs = system.GetFilesystem();
        if (vfs) {
            const auto file = vfs->OpenFile(file_name.toStdString(), FileSys::OpenMode::Read);
            if (file) {
                auto loader = Loader::GetLoader(system, file);
                if (loader) {
                    std::string loaded_title;
                    if (loader->ReadTitle(loaded_title) == Loader::ResultStatus::Success && !loaded_title.empty()) {
                        title = QString::fromStdString(loaded_title);
                    }
                }
            }
        }
    }
    if (title.isEmpty() && !file_name.isEmpty()) {
        QFileInfo fi(file_name);
        title = fi.completeBaseName();
    }
    if (title.isEmpty()) {
        title = StormLang(QStringLiteral("Игра Nintendo Switch"), QStringLiteral("Nintendo Switch Game"));
    }
    return title;
}

QString ConfigurePerGameCheats::GetCheatsDirectoryPath() const {
    const auto cheats_base = Common::FS::GetEdenPath(Common::FS::EdenPath::EdenDir) / "cheats";
    const auto title_dir = cheats_base / fmt::format("{:016X}", title_id);
    return QString::fromStdString(Common::FS::PathToUTF8String(title_dir));
}

QString ConfigurePerGameCheats::GetCheatsFilePath() const {
    const auto dir_path = GetCheatsDirectoryPath();
    QString clean_build_id = build_id_str.trimmed().toUpper();
    if (clean_build_id.isEmpty()) {
        clean_build_id = QString(QStringLiteral("%1")).arg(title_id, 16, 16, QLatin1Char('0')).toUpper();
    }
    return QDir(dir_path).filePath(QStringLiteral("%1.txt").arg(clean_build_id));
}

void ConfigurePerGameCheats::LoadCheats() {
    cheat_items.clear();
    const auto dir_path = GetCheatsDirectoryPath();
    QDir dir(dir_path);
    dir.mkpath(dir_path);

    // Auto-extract cheats from offline bundled multi-DB archive (non-destructive merge).
    Common::CheatBundle::ExtractForTitle(
        title_id,
        Common::FS::GetEdenPath(Common::FS::EdenPath::EdenDir) / "cheats" /
            fmt::format("{:016X}", title_id));

    const auto disabled = Settings::GetDisabledAddons(title_id);
    const bool has_explicit_enabled_tags = std::any_of(disabled.cbegin(), disabled.cend(), [](const std::string& s) {
        return s.starts_with("__ENABLED__:");
    });
    QSet<QString> file_enabled_names;
    QFile enabled_file(dir.filePath(QStringLiteral("enabled_cheats.txt")));
    if (enabled_file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        QTextStream es(&enabled_file);
        while (!es.atEnd()) {
            QString ln = es.readLine().trimmed();
            if (ln.startsWith(QLatin1Char('[')) && ln.endsWith(QLatin1Char(']')) && ln.size() >= 2) {
                ln = ln.mid(1, ln.size() - 2).trimmed();
            }
            if (!ln.isEmpty()) {
                file_enabled_names.insert(ln);
            }
        }
    }

    const QStringList txt_files = dir.entryList(QStringList() << QStringLiteral("*.txt"), QDir::Files);
    for (const auto& fname : txt_files) {
        if (fname.compare(QStringLiteral("enabled_cheats.txt"), Qt::CaseInsensitive) == 0 ||
            fname.compare(QStringLiteral("ATTRIBUTION.txt"), Qt::CaseInsensitive) == 0) {
            continue;
        }
        const QString full_path = dir.filePath(fname);
        QFile file(full_path);
        if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) continue;

        const QString all_content = QString::fromUtf8(file.readAll());
        file.close();

        if (IsBogusCheatText(all_content)) {
            QFile::remove(full_path);
            continue;
        }

        QString bid_label = fname.left(fname.lastIndexOf(QLatin1Char('.'))).toUpper();
        if (bid_label == QStringLiteral("CHEATS") || bid_label == QString(QStringLiteral("%1")).arg(title_id, 16, 16, QLatin1Char('0')).toUpper()) {
            bid_label = StormLang(QStringLiteral("Все версии"), QStringLiteral("All Versions"));
        }

        QTextStream stream(all_content.toUtf8());
        QString current_cheat_name;
        QString current_cheat_code;

        auto append_cheat_if_unique = [&](const QString& cname, const QString& ccode) {
            if (cname.isEmpty() || ccode.isEmpty()) {
                return;
            }
            const bool is_enabled =
                (has_explicit_enabled_tags &&
                 std::find(disabled.cbegin(), disabled.cend(), "__ENABLED__:" + cname.toStdString()) !=
                     disabled.cend()) ||
                (!has_explicit_enabled_tags && file_enabled_names.contains(cname));
            const bool exists = std::any_of(cheat_items.cbegin(), cheat_items.cend(), [&](const CheatItem& ci) {
                return ci.name == cname && ci.build_id.compare(bid_label, Qt::CaseInsensitive) == 0;
            });
            if (!exists) {
                cheat_items.push_back({cname, ccode.trimmed(), bid_label, is_enabled, false});
            }
        };

        while (!stream.atEnd()) {
            QString line = stream.readLine().trimmed();
            if (line.isEmpty() || line.startsWith(QStringLiteral("#")) || line.startsWith(QStringLiteral("//")) || line.startsWith(QStringLiteral(";"))) continue;

            if (line.startsWith(QStringLiteral("[")) && line.contains(QStringLiteral("]"))) {
                append_cheat_if_unique(current_cheat_name, current_cheat_code);
                int close_idx = line.indexOf(QLatin1Char(']'));
                current_cheat_name = line.mid(1, close_idx - 1).trimmed();
                current_cheat_code.clear();
            } else {
                current_cheat_code += line + QStringLiteral("\n");
            }
        }

        append_cheat_if_unique(current_cheat_name, current_cheat_code);
    }

    PopulateCheatTree();
}

void ConfigurePerGameCheats::PopulateCheatTree() {
    tree_widget->blockSignals(true);
    tree_widget->clear();

    const auto pal = StormTheme::GetThemePalette();
    const QString search_query = search_field->text().trimmed();
    int enabled_count = 0;
    const bool is_game_running = system.IsPoweredOn() && (system.GetApplicationProcessProgramID() == title_id);

    int displayed_count = 0;
    for (int i = 0; i < cheat_items.size(); i++) {
        const auto& item = cheat_items[i];
        if (!search_query.isEmpty() && !item.name.contains(search_query, Qt::CaseInsensitive)) {
            continue;
        }

        if (item.enabled) {
            enabled_count++;
        }
        displayed_count++;

        auto* tree_item = new QTreeWidgetItem(tree_widget);
        tree_item->setText(0, item.name.toUpper());
        tree_item->setTextAlignment(0, Qt::AlignLeft | Qt::AlignVCenter);
        tree_item->setCheckState(0, item.enabled ? Qt::Checked : Qt::Unchecked);
        tree_item->setData(0, Qt::UserRole, i);

        // Tooltip with full instructions
        const QString tip = QStringLiteral("%1\n\n%2").arg(item.name, item.code.trimmed());
        tree_item->setToolTip(0, tip);
        tree_item->setToolTip(1, tip);
        tree_item->setToolTip(2, tip);

        if (is_game_running && item.enabled) {
            tree_item->setText(1, StormLang(QStringLiteral("АКТИВЕН В ИГРЕ"), QStringLiteral("ACTIVE IN-GAME")));
            tree_item->setForeground(1, QColor(pal.accent));
        } else if (item.enabled) {
            tree_item->setText(1, StormLang(QStringLiteral("ВКЛЮЧЁН"), QStringLiteral("ENABLED")));
            tree_item->setForeground(1, QColor(QStringLiteral("#34D399")));
        } else {
            tree_item->setText(1, StormLang(QStringLiteral("ВЫКЛЮЧЕН"), QStringLiteral("DISABLED")));
            tree_item->setForeground(1, QColor(pal.textSecondary));
        }
        tree_item->setTextAlignment(1, Qt::AlignCenter);

        const QString bid_upper = item.build_id.isEmpty()
            ? StormLang(QStringLiteral("ВСЕ ВЕРСИИ"), QStringLiteral("ALL VERSIONS"))
            : item.build_id.toUpper();
        const bool is_active_build =
            !build_id_str.isEmpty() && !item.build_id.isEmpty() &&
            item.build_id.compare(build_id_str, Qt::CaseInsensitive) == 0;

        if (is_active_build) {
            const QString badge = StormLang(QStringLiteral("АКТИВНЫЙ"), QStringLiteral("ACTIVE"));
            tree_item->setText(2, QStringLiteral("%1 [%2]").arg(bid_upper, badge));
            tree_item->setForeground(2, QColor(pal.accent));
            QFont bid_font = tree_item->font(2);
            bid_font.setBold(true);
            tree_item->setFont(2, bid_font);
            const QColor accent_c(pal.accent);
            const QBrush row_tint(QColor(accent_c.red(), accent_c.green(), accent_c.blue(), 26));
            tree_item->setBackground(0, row_tint);
            tree_item->setBackground(1, row_tint);
            tree_item->setBackground(2, row_tint);
            tree_item->setToolTip(
                2,
                tip + QStringLiteral("\n\n") +
                    StormLang(QStringLiteral("Совпадает с активным Build ID игры"),
                              QStringLiteral("Matches active game Build ID")));
        } else {
            tree_item->setText(2, bid_upper);
            tree_item->setForeground(2, QColor(pal.textSecondary));
        }
        tree_item->setTextAlignment(2, Qt::AlignCenter);
    }

    if (cheat_items.isEmpty()) {
        if (list_stack) {
            list_stack->setCurrentWidget(empty_overlay_label);
        }
        status_label->setText(StormLang(
            QStringLiteral("Чит-коды не найдены."),
            QStringLiteral("No cheats found.")
        ));
    } else {
        if (list_stack) {
            list_stack->setCurrentWidget(tree_widget);
        }
        status_label->setText(StormLang(
            QStringLiteral("Всего читов: <b>%1</b> &nbsp;|&nbsp; Включено: <b style='color:%2;'>%3</b> &nbsp;|&nbsp; Статус: <b>%4</b>")
                .arg(cheat_items.size())
                .arg(pal.accent)
                .arg(enabled_count)
                .arg(is_game_running ? StormLang(QStringLiteral("Применяются в реальном времени"), QStringLiteral("Applied in real time"))
                                     : StormLang(QStringLiteral("Готовы к запуску"), QStringLiteral("Ready to run"))),
            QStringLiteral("Total cheats: <b>%1</b> &nbsp;|&nbsp; Enabled: <b style='color:%2;'>%3</b> &nbsp;|&nbsp; Status: <b>%4</b>")
                .arg(cheat_items.size())
                .arg(pal.accent)
                .arg(enabled_count)
                .arg(is_game_running ? StormLang(QStringLiteral("Применяются в реальном времени"), QStringLiteral("Applied in real time"))
                                     : StormLang(QStringLiteral("Готовы к запуску"), QStringLiteral("Ready to run")))
        ));
    }
    tree_widget->blockSignals(false);
}

void ConfigurePerGameCheats::OnItemChanged(QTreeWidgetItem* item, int column) {
    if (column != 0 || !item) return;

    int idx = item->data(0, Qt::UserRole).toInt();
    if (idx >= 0 && idx < cheat_items.size()) {
        const bool is_checked = (item->checkState(0) == Qt::Checked);
        cheat_items[idx].enabled = is_checked;
        const auto pal = StormTheme::GetThemePalette();
        const bool is_game_running = system.IsPoweredOn() && (system.GetApplicationProcessProgramID() == title_id);
        if (is_game_running && is_checked) {
            item->setText(1, StormLang(QStringLiteral("АКТИВЕН В ИГРЕ"), QStringLiteral("ACTIVE IN-GAME")));
            item->setForeground(1, QColor(pal.accent));
        } else if (is_checked) {
            item->setText(1, StormLang(QStringLiteral("ВКЛЮЧЁН"), QStringLiteral("ENABLED")));
            item->setForeground(1, QColor(QStringLiteral("#34D399")));
        } else {
            item->setText(1, StormLang(QStringLiteral("ВЫКЛЮЧЕН"), QStringLiteral("DISABLED")));
            item->setForeground(1, QColor(pal.textSecondary));
        }
    }

    int enabled_count = 0;
    for (const auto& it : cheat_items) {
        if (it.enabled) enabled_count++;
    }
    const auto pal = StormTheme::GetThemePalette();
    const bool is_game_running = system.IsPoweredOn() && (system.GetApplicationProcessProgramID() == title_id);
    status_label->setText(StormLang(
        QStringLiteral("Всего читов: <b>%1</b> &nbsp;|&nbsp; Включено: <b style='color:%2;'>%3</b> &nbsp;|&nbsp; Статус: <b>%4</b>")
            .arg(cheat_items.size())
            .arg(pal.accent)
            .arg(enabled_count)
            .arg(is_game_running ? StormLang(QStringLiteral("Применяются в реальном времени"), QStringLiteral("Applied in real time"))
                                 : StormLang(QStringLiteral("Готовы к запуску"), QStringLiteral("Ready to run"))),
        QStringLiteral("Total cheats: <b>%1</b> &nbsp;|&nbsp; Enabled: <b style='color:%2;'>%3</b> &nbsp;|&nbsp; Status: <b>%4</b>")
            .arg(cheat_items.size())
            .arg(pal.accent)
            .arg(enabled_count)
            .arg(is_game_running ? StormLang(QStringLiteral("Применяются в реальном времени"), QStringLiteral("Applied in real time"))
                                 : StormLang(QStringLiteral("Готовы к запуску"), QStringLiteral("Ready to run")))
    ));

    ApplyConfiguration();
    emit CheatsChanged();
}

void ConfigurePerGameCheats::OnFilterTextChanged(const QString& /*text*/) {
    PopulateCheatTree();
}

void ConfigurePerGameCheats::OnSelectAll() {
    for (auto& item : cheat_items) {
        item.enabled = true;
    }
    PopulateCheatTree();
    ApplyConfiguration();
    emit CheatsChanged();
}

void ConfigurePerGameCheats::OnDeselectAll() {
    for (auto& item : cheat_items) {
        item.enabled = false;
    }
    PopulateCheatTree();
    ApplyConfiguration();
    emit CheatsChanged();
}

void ConfigurePerGameCheats::OnOpenCheatsFolder() {
    const auto dir_path = GetCheatsDirectoryPath();
    QDir().mkpath(dir_path);
    QDesktopServices::openUrl(QUrl::fromLocalFile(dir_path));
}

namespace {

class CheatDownloadJob : public QObject {
public:
    CheatDownloadJob(QObject* parent, QString tid_hex, QString bid_hex, QString dir_path,
                     std::function<void()> on_complete)
        : QObject(parent),
          m_nam(StormNetwork::SharedManager()),
          m_timeout_timer(new QTimer(this)),
          m_tid_hex(std::move(tid_hex)),
          m_bid_hex(std::move(bid_hex)),
          m_bid_lower(m_bid_hex.toLower()),
          m_dir_path(std::move(dir_path)),
          m_on_complete(std::move(on_complete)) {
        m_timeout_timer->setSingleShot(true);
    }

    ~CheatDownloadJob() override {
        if (m_timeout_timer) {
            m_timeout_timer->stop();
            m_timeout_timer->disconnect(this);
        }
        if (m_active_reply) {
            QNetworkReply* reply = m_active_reply.data();
            m_active_reply = nullptr;
            reply->disconnect(this);
            reply->abort();
            reply->deleteLater();
        }
    }

    void Start() {
        QTimer::singleShot(10000, this, [this]() { Finish(); });
        StartDb1Hamlet();
    }

private:
    struct PendingGithubFile {
        QString file_bid;
        QString download_url;
    };

    void SaveCleanBidFile(const QString& raw_bid, const QString& cheat_body) const {
        QString clean_bid = raw_bid.trimmed().toUpper();
        if (clean_bid.length() != 16 && m_bid_hex.length() == 16) {
            clean_bid = m_bid_hex;
        }
        if (clean_bid.length() != 16 || cheat_body.trimmed().isEmpty() ||
            IsBogusCheatText(cheat_body)) {
            return;
        }
        QFile bid_file(QDir(m_dir_path).filePath(QStringLiteral("%1.txt").arg(clean_bid)));
        if (bid_file.open(QIODevice::WriteOnly | QIODevice::Text)) {
            QTextStream stream(&bid_file);
            stream << cheat_body.trimmed() << QStringLiteral("\n\n");
            bid_file.close();
        }
    }

    void FetchAsync(const QString& url_str, int timeout_ms,
                    std::function<void(int, const QByteArray&)> callback) {
        m_timeout_timer->stop();
        m_timeout_timer->disconnect(this);
        if (m_active_reply) {
            QNetworkReply* prev = m_active_reply.data();
            m_active_reply = nullptr;
            prev->disconnect(this);
            prev->abort();
            prev->deleteLater();
        }

        QNetworkRequest request{QUrl(url_str)};
        request.setHeader(QNetworkRequest::UserAgentHeader,
                          QStringLiteral("STORM_SWITCH_Emulator/20.9.0"));
        request.setTransferTimeout(std::min(timeout_ms, 5000));
        request.setAttribute(QNetworkRequest::Http2AllowedAttribute, false);
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                             QNetworkRequest::NoLessSafeRedirectPolicy);

        QNetworkReply* reply = m_nam->get(request);
        m_active_reply = reply;
        auto completed = std::make_shared<bool>(false);
        auto shared_cb =
            std::make_shared<std::function<void(int, const QByteArray&)>>(std::move(callback));

        connect(m_timeout_timer, &QTimer::timeout, this, [this, reply, completed, shared_cb]() {
            if (*completed) {
                return;
            }
            *completed = true;
            if (m_active_reply == reply) {
                m_active_reply = nullptr;
            }
            reply->disconnect(this);
            reply->abort();
            reply->deleteLater();
            (*shared_cb)(0, QByteArray{});
        });

        connect(reply, &QNetworkReply::finished, this, [this, reply, completed, shared_cb]() {
            if (*completed) {
                return;
            }
            *completed = true;
            m_timeout_timer->stop();
            if (m_active_reply == reply) {
                m_active_reply = nullptr;
            }
            int status_code = 0;
            QByteArray data;
            if (reply->error() == QNetworkReply::NoError) {
                status_code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
                data = reply->readAll();
            }
            reply->deleteLater();
            (*shared_cb)(status_code, data);
        });

        m_timeout_timer->start(timeout_ms);
    }

    void ParseHamletJson(const QByteArray& resp_data) {
        const QJsonDocument doc = QJsonDocument::fromJson(resp_data);
        if (!doc.isObject()) return;
        const QJsonObject root = doc.object();
        for (auto it = root.begin(); it != root.end(); ++it) {
            const QString cur_bid = it.key().trimmed().toUpper();
            const QJsonObject bid_cheats = it.value().toObject();
            QString bid_file_content;
            for (auto c_it = bid_cheats.begin(); c_it != bid_cheats.end(); ++c_it) {
                const QString body = c_it.value().toString().trimmed();
                if (!body.isEmpty() && !IsBogusCheatText(body)) {
                    bid_file_content += body + QStringLiteral("\n\n");
                }
            }
            if (!bid_file_content.isEmpty()) {
                SaveCleanBidFile(cur_bid, bid_file_content);
            }
        }
    }

    // DB 1: HamletDuFromage switch-cheats-db (jsDelivr CDN + live GitHub Raw + Switch 2 Edition fallback)
    void StartDb1Hamlet() {
        const QString url = QStringLiteral(
            "https://cdn.jsdelivr.net/gh/HamletDuFromage/switch-cheats-db@master/cheats/%1.json")
                                .arg(m_tid_hex);
        FetchAsync(url, 7000, [this](int code, const QByteArray& resp_data) {
            if (code == 200 && !resp_data.isEmpty()) {
                ParseHamletJson(resp_data);
                StartDb2Tinfoil();
                return;
            }
            const QString raw_url = QStringLiteral(
                "https://raw.githubusercontent.com/HamletDuFromage/switch-cheats-db/master/cheats/%1.json")
                                        .arg(m_tid_hex);
            FetchAsync(raw_url, 7000, [this](int rcode, const QByteArray& rdata) {
                if (rcode == 200 && !rdata.isEmpty()) {
                    ParseHamletJson(rdata);
                } else if (m_tid_hex.startsWith(QStringLiteral("0400")) && m_tid_hex.length() == 16) {
                    const QString sw1_tid = QStringLiteral("0100") + m_tid_hex.mid(4);
                    const QString sw1_url = QStringLiteral(
                        "https://raw.githubusercontent.com/HamletDuFromage/switch-cheats-db/master/cheats/%1.json")
                                                .arg(sw1_tid);
                    FetchAsync(sw1_url, 6000, [this](int scode, const QByteArray& sdata) {
                        if (scode == 200 && !sdata.isEmpty()) {
                            ParseHamletJson(sdata);
                        }
                        StartDb2Tinfoil();
                    });
                    return;
                }
                StartDb2Tinfoil();
            });
        });
    }

    // DB 2: Tinfoil Media API
    void StartDb2Tinfoil() {
        const QString url = QStringLiteral("https://tinfoil.media/api/cheats/%1").arg(m_tid_hex);
        FetchAsync(url, 7000, [this](int code, const QByteArray& resp_data) {
            if (code == 200 && !resp_data.isEmpty()) {
                const QJsonDocument doc = QJsonDocument::fromJson(resp_data);
                if (doc.isArray()) {
                    QMap<QString, QString> bid_map;
                    for (const auto& item_val : doc.array()) {
                        const QJsonObject item = item_val.toObject();
                        QString c_name = item.value(QStringLiteral("name")).toString().trimmed();
                        QString c_bid =
                            item.value(QStringLiteral("build_id")).toString().trimmed().toUpper();
                        const QString c_source =
                            item.value(QStringLiteral("source")).toString().trimmed();
                        if (c_name.isEmpty() || c_source.isEmpty()) {
                            continue;
                        }
                        if (c_bid.isEmpty() && m_bid_hex.length() == 16) {
                            c_bid = m_bid_hex;
                        }
                        if (c_bid.length() != 16) {
                            continue;
                        }
                        if (!c_name.startsWith(QLatin1Char('['))) {
                            c_name = QStringLiteral("[%1]").arg(c_name);
                        }
                        if (!c_name.endsWith(QLatin1Char(']'))) {
                            c_name = QStringLiteral("%1]").arg(c_name);
                        }
                        bid_map[c_bid] += QStringLiteral("%1\n%2\n\n").arg(c_name, c_source);
                    }
                    for (auto it = bid_map.begin(); it != bid_map.end(); ++it) {
                        SaveCleanBidFile(it.key(), it.value());
                    }
                }
            }
            StartDb3Chansey();
        });
    }

    // DB 3: ChanseyIsTheBest NX-60FPS-RES-GFX-Cheats (BuildID uppercase .txt)
    void StartDb3Chansey() {
        if (m_bid_hex.length() != 16) {
            StartDb4Ibnux();
            return;
        }
        const QString url =
            QStringLiteral("https://cdn.jsdelivr.net/gh/ChanseyIsTheBest/"
                           "NX-60FPS-RES-GFX-Cheats@main/titles/%1/cheats/%2.txt")
                .arg(m_tid_hex, m_bid_hex);
        FetchAsync(url, 6000, [this](int code, const QByteArray& resp_data) {
            if (code == 200 && !resp_data.isEmpty()) {
                const QString text = QString::fromUtf8(resp_data);
                if (!text.trimmed().isEmpty() && !IsBogusCheatText(text)) {
                    SaveCleanBidFile(m_bid_hex, text);
                }
            }
            StartDb4Ibnux();
        });
    }

    // DB 4: ibnux switch-cheat master (BuildID lowercase .txt)
    void StartDb4Ibnux() {
        if (m_bid_hex.length() != 16) {
            StartDb5IbnuxListing();
            return;
        }
        const QString url =
            QStringLiteral("https://cdn.jsdelivr.net/gh/ibnux/switch-cheat@master/"
                           "atmosphere/titles/%1/cheats/%2.txt")
                .arg(m_tid_hex, m_bid_lower);
        FetchAsync(url, 6000, [this](int code, const QByteArray& resp_data) {
            if (code == 200 && !resp_data.isEmpty()) {
                const QString text = QString::fromUtf8(resp_data);
                if (!text.trimmed().isEmpty() && !IsBogusCheatText(text)) {
                    SaveCleanBidFile(m_bid_hex, text);
                }
            }
            StartDb5IbnuxListing();
        });
    }

    // DB 5: ibnux switch-cheat directory listing API fallback
    void StartDb5IbnuxListing() {
        const QString url =
            QStringLiteral("https://api.github.com/repos/ibnux/switch-cheat/contents/"
                           "atmosphere/titles/%1/cheats")
                .arg(m_tid_hex);
        FetchAsync(url, 6000, [this](int code, const QByteArray& resp_data) {
            if (code == 200 && !resp_data.isEmpty()) {
                const QJsonDocument doc = QJsonDocument::fromJson(resp_data);
                if (doc.isArray()) {
                    for (const auto& item_val : doc.array()) {
                        const QJsonObject file_obj = item_val.toObject();
                        const QString entry_name =
                            file_obj.value(QStringLiteral("name")).toString().trimmed();
                        const QString download_url =
                            file_obj.value(QStringLiteral("download_url")).toString().trimmed();
                        if (entry_name.endsWith(QStringLiteral(".txt"), Qt::CaseInsensitive) &&
                            !download_url.isEmpty()) {
                            const QString file_bid =
                                entry_name.left(entry_name.lastIndexOf(QLatin1Char('.')))
                                    .trimmed()
                                    .toUpper();
                            if (file_bid.length() == 16) {
                                const QString local_path = QDir(m_dir_path).filePath(
                                    QStringLiteral("%1.txt").arg(file_bid));
                                if (!QFile::exists(local_path)) {
                                    m_pending_github_files.push_back({file_bid, download_url});
                                }
                            }
                        }
                    }
                }
            }
            StartDb6ChanseyListing();
        });
    }

    // DB 6: ChanseyIsTheBest NX-60FPS-RES-GFX-Cheats directory listing API (all BuildIDs)
    void StartDb6ChanseyListing() {
        const QString url = QStringLiteral(
            "https://api.github.com/repos/ChanseyIsTheBest/NX-60FPS-RES-GFX-Cheats/contents/"
            "titles/%1/cheats").arg(m_tid_hex);
        FetchAsync(url, 6000, [this](int code, const QByteArray& resp_data) {
            if (code == 200 && !resp_data.isEmpty()) {
                const QJsonDocument doc = QJsonDocument::fromJson(resp_data);
                if (doc.isArray()) {
                    for (const auto& item_val : doc.array()) {
                        const QJsonObject file_obj = item_val.toObject();
                        const QString entry_name =
                            file_obj.value(QStringLiteral("name")).toString().trimmed();
                        const QString download_url =
                            file_obj.value(QStringLiteral("download_url")).toString().trimmed();
                        if (entry_name.endsWith(QStringLiteral(".txt"), Qt::CaseInsensitive) &&
                            !download_url.isEmpty()) {
                            const QString file_bid =
                                entry_name.left(entry_name.lastIndexOf(QLatin1Char('.')))
                                    .trimmed().toUpper();
                            if (file_bid.length() == 16) {
                                const QString local_path = QDir(m_dir_path).filePath(
                                    QStringLiteral("%1.txt").arg(file_bid));
                                if (!QFile::exists(local_path)) {
                                    m_pending_github_files.push_back({file_bid, download_url});
                                }
                            }
                        }
                    }
                }
            }
            StartNextGithubFile();
        });
    }

    void StartNextGithubFile() {
        while (m_github_index < m_pending_github_files.size()) {
            const PendingGithubFile entry = m_pending_github_files[m_github_index];
            ++m_github_index;
            const QString local_path =
                QDir(m_dir_path).filePath(QStringLiteral("%1.txt").arg(entry.file_bid));
            if (QFile::exists(local_path)) {
                continue;
            }
            FetchAsync(entry.download_url, 6000,
                       [this, file_bid = entry.file_bid](int f_code, const QByteArray& f_data) {
                           if (f_code == 200 && !f_data.isEmpty()) {
                               const QString text = QString::fromUtf8(f_data);
                               if (!text.trimmed().isEmpty() && !IsBogusCheatText(text)) {
                                   SaveCleanBidFile(file_bid, text);
                               }
                           }
                           StartNextGithubFile();
                       });
            return;
        }
        Finish();
    }

    void Finish() {
        if (m_finished) {
            return;
        }
        m_finished = true;
        auto cb = std::move(m_on_complete);
        deleteLater();
        if (cb) {
            cb();
        }
    }

    QNetworkAccessManager* m_nam{nullptr};
    QPointer<QNetworkReply> m_active_reply;
    QTimer* m_timeout_timer{nullptr};
    QString m_tid_hex;
    QString m_bid_hex;
    QString m_bid_lower;
    QString m_dir_path;
    std::function<void()> m_on_complete;
    QVector<PendingGithubFile> m_pending_github_files;
    qsizetype m_github_index{0};
    bool m_finished{false};
};

} // namespace

void ConfigurePerGameCheats::OnDownloadOnlineCheats() {
    if (active_download_job) {
        return;
    }

    const auto tid_hex = QString(QStringLiteral("%1")).arg(title_id, 16, 16, QLatin1Char('0')).toUpper();
    const auto bid_hex = build_id_str.trimmed().toUpper();
    const auto dir_path = GetCheatsDirectoryPath();
    QDir().mkpath(dir_path);

    download_button->setEnabled(false);
    download_button->setText(StormLang(QStringLiteral("Загрузка..."), QStringLiteral("Downloading...")));

    QPointer<ConfigurePerGameCheats> self(this);
    auto* job = new CheatDownloadJob(this, tid_hex, bid_hex, dir_path, [self]() {
        if (!self) {
            return;
        }
        self->active_download_job = nullptr;
        self->download_button->setEnabled(true);
        self->download_button->setText(
            StormLang(QStringLiteral("Скачать читы"), QStringLiteral("Download Cheats")));

        self->LoadCheats();
        emit self->CheatsChanged();

        if (!self->cheat_items.isEmpty()) {
            QMessageBox::information(
                self.data(),
                StormLang(QStringLiteral("Читы загружены"), QStringLiteral("Cheats Downloaded")),
                StormLang(
                    QStringLiteral("Успешно загружена база чит-кодов из проверенных источников!\n"
                                   "Найдено уникальных читов: %1")
                        .arg(self->cheat_items.size()),
                    QStringLiteral("Successfully loaded cheat database from verified sources!\n"
                                   "Found unique cheats: %1")
                        .arg(self->cheat_items.size())));
        } else {
            QMessageBox::information(
                self.data(), StormLang(QStringLiteral("Чит-коды"), QStringLiteral("Cheats")),
                StormLang(
                    QStringLiteral("Для данной версии/сборки игры читы в базах пока не найдены."),
                    QStringLiteral(
                        "No cheats found in online databases for this version/build yet.")));
        }
    });
    active_download_job = job;
    job->Start();
}

void ConfigurePerGameCheats::OnAddCustomCheat() {
    const auto pal = StormTheme::GetThemePalette();

    QDialog dialog(this);
    dialog.setWindowTitle(StormLang(QStringLiteral("Добавить чит-код"), QStringLiteral("Add Custom Cheat")));
    dialog.resize(500, 360);
    dialog.setStyleSheet(StormDesign::BuildDialogStylesheet(pal));

    auto* layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(14, 14, 14, 14);
    layout->setSpacing(8);

    auto* name_lbl = new QLabel(StormLang(QStringLiteral("Название чита:"), QStringLiteral("Cheat Name:")), &dialog);
    name_lbl->setStyleSheet(QStringLiteral("font-weight: bold; color: %1;").arg(pal.textPrimary));
    layout->addWidget(name_lbl);

    auto* name_edit = new QLineEdit(&dialog);
    name_edit->setPlaceholderText(StormLang(
        QStringLiteral("Например: Бесконечные жизни или 999 монет"),
        QStringLiteral("Example: Infinite Health or Max Gold")
    ));
    layout->addWidget(name_edit);

    auto* code_lbl = new QLabel(StormLang(QStringLiteral("Код чита (формат Atmosphere):"), QStringLiteral("Cheat Code (Atmosphere format):")), &dialog);
    code_lbl->setStyleSheet(QStringLiteral("font-weight: bold; color: %1;").arg(pal.textPrimary));
    layout->addWidget(code_lbl);

    auto* code_edit = new QTextEdit(&dialog);
    code_edit->setPlaceholderText(QStringLiteral("04000000 01234567 00000001\n580F0000 01234568\n..."));
    code_edit->setFontFamily(QStringLiteral("Courier New"));
    layout->addWidget(code_edit, 1);

    auto* btn_box = new QHBoxLayout();
    btn_box->setSpacing(8);

    auto* cancel_btn = new QPushButton(StormLang(QStringLiteral("Отмена"), QStringLiteral("Cancel")), &dialog);
    StormDesign::ApplyDynamicProperty(cancel_btn, "stormVariant", QStringLiteral("secondary"));
    auto* ok_btn = new QPushButton(StormLang(QStringLiteral("Сохранить чит"), QStringLiteral("Save Cheat")), &dialog);
    StormDesign::ApplyDynamicProperty(ok_btn, "stormVariant", QStringLiteral("primary"));

    btn_box->addStretch(1);
    btn_box->addWidget(cancel_btn);
    btn_box->addWidget(ok_btn);
    layout->addLayout(btn_box);

    connect(ok_btn, &QPushButton::clicked, &dialog, &QDialog::accept);
    connect(cancel_btn, &QPushButton::clicked, &dialog, &QDialog::reject);

    if (dialog.exec() == QDialog::Accepted) {
        QString cheat_name = name_edit->text().trimmed();
        QString cheat_code = code_edit->toPlainText().trimmed();
        if (cheat_name.isEmpty() || cheat_code.isEmpty()) {
            QMessageBox::warning(this, StormLang(QStringLiteral("Ошибка"), QStringLiteral("Error")),
                                 StormLang(QStringLiteral("Название и код чита не могут быть пустыми!"),
                                           QStringLiteral("Cheat name and code cannot be empty!")));
            return;
        }

        cheat_items.push_back({cheat_name, cheat_code, StormLang(QStringLiteral("Пользовательский"), QStringLiteral("Custom")), false, true});
        SaveCheatsToFile();
        PopulateCheatTree();
        ApplyConfiguration();
        emit CheatsChanged();
    }
}

void ConfigurePerGameCheats::SaveCheatsToFile() {
    const auto dir_path = GetCheatsDirectoryPath();
    QDir().mkpath(dir_path);
    const QString target_bid = build_id_str.trimmed().toUpper();
    QMap<QString, QString> per_bid_content;
    QString custom_content;
    for (const auto& item : cheat_items) {
        const QString block = QStringLiteral("[%1]\n%2\n\n").arg(item.name, item.code.trimmed());
        if (item.is_custom) {
            custom_content += block;
            if (target_bid.length() == 16) {
                per_bid_content[target_bid] += block;
            }
        } else if (item.build_id.length() == 16) {
            per_bid_content[item.build_id.toUpper()] += block;
        } else if (target_bid.length() == 16) {
            per_bid_content[target_bid] += block;
        }
    }
    for (auto it = per_bid_content.cbegin(); it != per_bid_content.cend(); ++it) {
        const QString dst = QDir(dir_path).filePath(QStringLiteral("%1.txt").arg(it.key()));
        const QString tmp = dst + QStringLiteral(".tmp");
        QFile f(tmp);
        if (f.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
            QTextStream stream(&f);
            stream << it.value();
            f.close();
            QFile::remove(dst);
            QFile::rename(tmp, dst);
        }
    }
    if (!custom_content.isEmpty()) {
        const QString cdst = QDir(dir_path).filePath(QStringLiteral("custom.txt"));
        const QString ctmp = cdst + QStringLiteral(".tmp");
        QFile cf(ctmp);
        if (cf.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
            QTextStream stream(&cf);
            stream << custom_content;
            cf.close();
            QFile::remove(cdst);
            QFile::rename(ctmp, cdst);
        }
    }
}

void ConfigurePerGameCheats::ApplyConfiguration() {
    SaveCheatsToFile();

    std::vector<std::string> new_disabled;
    std::scoped_lock disabled_lock{Settings::disabled_addons_mutex};
    const auto& current_disabled = Settings::values.disabled_addons[title_id];
    for (const auto& entry : current_disabled) {
        if (!entry.starts_with("__ENABLED__:")) {
            bool is_cheat_name = std::any_of(cheat_items.cbegin(), cheat_items.cend(), [&](const CheatItem& ci) {
                return ci.name.toStdString() == entry;
            });
            if (!is_cheat_name) {
                new_disabled.push_back(entry);
            }
        }
    }

    Core::Memory::CheatList active_cheat_list;
    const Core::Memory::TextCheatParser parser{true};

    for (const auto& item : cheat_items) {
        if (!item.enabled) {
            new_disabled.push_back(item.name.toStdString());
        } else {
            new_disabled.push_back("__ENABLED__:" + item.name.toStdString());
            std::string formatted = fmt::format("[{}]\n{}\n", item.name.toStdString(), item.code.toStdString());
            active_cheat_list.Append(parser.Parse(formatted));
        }
    }

    Settings::values.disabled_addons[title_id] = std::move(new_disabled);

    // Persist enabled_cheats.txt atomically so PatchManager::CreateCheatList activates cheats across restarts.
    const auto dir_path = GetCheatsDirectoryPath();
    QDir().mkpath(dir_path);
    const QString enabled_dst = QDir(dir_path).filePath(QStringLiteral("enabled_cheats.txt"));
    const QString enabled_tmp = enabled_dst + QStringLiteral(".tmp");
    QFile ef(enabled_tmp);
    if (ef.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        QTextStream es(&ef);
        for (const auto& item : cheat_items) {
            if (item.enabled) {
                es << item.name << QStringLiteral("\n[") << item.name << QStringLiteral("]\n");
            }
        }
        ef.close();
        QFile::remove(enabled_dst);
        QFile::rename(enabled_tmp, enabled_dst);
    }

    if (system.IsPoweredOn()) {
        const auto active_count = active_cheat_list.cheats.size();
        system.ReloadCheatList(std::move(active_cheat_list));
        LOG_INFO(Common, "Dynamically reloaded {} active cheat entries during gameplay for title_id=0x{:016X}",
                 active_count, title_id);
    }
}
