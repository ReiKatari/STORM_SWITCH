// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <chrono>
#include <filesystem>
#include <fstream>
#include <QDesktopServices>
#include <QDir>
#include <QDirIterator>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QMessageBox>
#include <QMetaObject>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QUrl>
#include <QVBoxLayout>

#include "common/fs/fs.h"
#include "common/fs/path_util.h"
#include "core/core.h"
#include "core/hle/service/filesystem/filesystem.h"
#include "qt_common/config/uisettings.h"
#include "qt_common/qt_common.h"
#include "storm_switch/nand_manager_dialog.h"
#include "storm_switch/common/storm_design_engine.h"
#include "storm_switch/common/storm_theme.h"
#include "storm_switch/configuration/storm_ui_structure_helper.h"

std::string GetActiveNandProfileName() {
    const auto active_file = Common::FS::GetEdenPath(Common::FS::EdenPath::EdenDir) / "nand_profiles" / "active_profile.txt";
    std::ifstream in(active_file);
    if (in.is_open()) {
        std::string name;
        std::getline(in, name);
        if (!name.empty()) {
            return name;
        }
    }
    return "Default";
}

void SetActiveNandProfileName(const std::string& name) {
    const auto prof_dir = Common::FS::GetEdenPath(Common::FS::EdenPath::EdenDir) / "nand_profiles";
    std::error_code ec;
    std::filesystem::create_directories(prof_dir, ec);
    std::ofstream out(prof_dir / "active_profile.txt", std::ios::trunc);
    if (out.is_open()) {
        out << name << std::endl;
    }
}

NandManagerDialog::NandManagerDialog(QWidget* parent, Core::System& system_)
    : QDialog(parent), system{system_} {
    setWindowTitle(tr("STORM SWITCH - Менеджер профилей NAND"));
    resize(1160, 700);
    setMinimumSize(680, 460);

    setProperty("_stormDialogThemed", true);
    const StormTheme::Palette pal = StormTheme::GetThemePalette();
    setStyleSheet(StormDesign::BuildDialogStylesheet(pal));

    auto* main_layout = new QVBoxLayout(this);
    main_layout->setContentsMargins(14, 14, 14, 14);
    main_layout->setSpacing(10);

    // Header info banner
    auto* banner = new QLabel(
        tr("<b>Менеджер виртуальных профилей NAND</b> позволяет разделять системную память Switch, "
           "установленные игры, прошивки и сохранения по независимым изолированным контейнерам.<br>"
           "Переключение профилей применяется мгновенно при перезапуске эмуляции."),
        this);
    const QColor acc(pal.accent);
    const QString banner_bg = QStringLiteral("rgba(%1, %2, %3, 26)").arg(acc.red()).arg(acc.green()).arg(acc.blue());
    banner->setStyleSheet(QStringLiteral("background: %1; border: 1px solid %2; border-radius: 6px; padding: 10px; color: %3;").arg(banner_bg, pal.accent, pal.textPrimary));
    main_layout->addWidget(banner);

    // Active profile indicator
    lbl_active_name = new QLabel(this);
    lbl_active_name->setStyleSheet(QStringLiteral("font-size: 13px; font-weight: bold; color: %1; padding: 4px 0;").arg(pal.is_light ? QStringLiteral("#047857") : QStringLiteral("#34D399")));
    main_layout->addWidget(lbl_active_name);

    auto* content_layout = new QHBoxLayout();
    content_layout->setSpacing(12);

    // Table of profiles
    table = new QTableWidget(this);
    table->setColumnCount(4);
    table->setHorizontalHeaderLabels({
        tr("Профиль NAND"),
        tr("Статус"),
        tr("Занято на диске"),
        tr("Сохранений игр")
    });
    table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->verticalHeader()->setVisible(false);

    connect(table, &QTableWidget::itemSelectionChanged, this, &NandManagerDialog::OnProfileSelected);
    content_layout->addWidget(table, 1);

    // Side Actions Layout
    auto* side_layout = new QVBoxLayout();
    side_layout->setSpacing(8);

    btn_set_active = new QPushButton(tr("Сделать активным"), this);
    btn_set_active->setProperty("primary", true);
    btn_set_active->setCursor(Qt::PointingHandCursor);
    connect(btn_set_active, &QPushButton::clicked, this, &NandManagerDialog::OnSetActive);
    side_layout->addWidget(btn_set_active);

    btn_create = new QPushButton(tr("Создать профиль..."), this);
    connect(btn_create, &QPushButton::clicked, this, &NandManagerDialog::OnCreateProfile);
    side_layout->addWidget(btn_create);

    btn_clone = new QPushButton(tr("Клонировать профиль..."), this);
    connect(btn_clone, &QPushButton::clicked, this, &NandManagerDialog::OnCloneProfile);
    side_layout->addWidget(btn_clone);

    btn_delete = new QPushButton(tr("Удалить профиль"), this);
    StormDesign::ApplyDynamicProperty(btn_delete, "stormVariant", QStringLiteral("danger"));
    connect(btn_delete, &QPushButton::clicked, this, &NandManagerDialog::OnDeleteProfile);
    side_layout->addWidget(btn_delete);

    side_layout->addSpacing(10);

    btn_open_folder = new QPushButton(tr("Открыть папку"), this);
    connect(btn_open_folder, &QPushButton::clicked, this, &NandManagerDialog::OnOpenFolder);
    side_layout->addWidget(btn_open_folder);

    btn_export = new QPushButton(tr("Экспорт копии..."), this);
    connect(btn_export, &QPushButton::clicked, this, &NandManagerDialog::OnExportBackup);
    side_layout->addWidget(btn_export);

    btn_import = new QPushButton(tr("Импорт копии..."), this);
    connect(btn_import, &QPushButton::clicked, this, &NandManagerDialog::OnImportBackup);
    side_layout->addWidget(btn_import);

    side_layout->addStretch(1);
    content_layout->addLayout(side_layout);

    main_layout->addLayout(content_layout);

    // Details label & background copy progress bar
    lbl_details = new QLabel(this);
    lbl_details->setStyleSheet(QStringLiteral("font-size: 11px; color: %1;").arg(pal.textPrimary));
    main_layout->addWidget(lbl_details);

    progress_bar = new QProgressBar(this);
    progress_bar->setRange(0, 100);
    progress_bar->setValue(0);
    progress_bar->setTextVisible(true);
    progress_bar->setVisible(false);
    main_layout->addWidget(progress_bar);

    // Bottom close button
    auto* bottom_layout = new QHBoxLayout();
    bottom_layout->addStretch(1);
    auto* close_btn = new QPushButton(tr("Закрыть"), this);
    connect(close_btn, &QPushButton::clicked, this, &QDialog::accept);
    bottom_layout->addWidget(close_btn);
    main_layout->addLayout(bottom_layout);

    RefreshProfiles();
    StormUI::StructureEngine::ModernizeForm(this);
    StormUI::StructureEngine::InstallEscDismiss(this);
}

NandManagerDialog::~NandManagerDialog() {
    cancel_copy.store(true);
    if (copy_thread.joinable()) {
        copy_thread.request_stop();
        copy_thread.join();
    }
}

void NandManagerDialog::SetUiBusy(bool busy) {
    table->setEnabled(!busy);
    btn_create->setEnabled(!busy);
    btn_import->setEnabled(!busy);
    if (busy) {
        btn_set_active->setEnabled(false);
        btn_clone->setEnabled(false);
        btn_delete->setEnabled(false);
        btn_open_folder->setEnabled(false);
        btn_export->setEnabled(false);
    } else {
        OnProfileSelected();
    }
}

void NandManagerDialog::StartAsyncCopy(const std::filesystem::path& src,
                                       const std::filesystem::path& dst,
                                       const QString& op_label,
                                       std::function<void(bool ok, const QString& err)> on_finished) {
    if (copy_thread.joinable()) {
        copy_thread.request_stop();
        copy_thread.join();
    }
    is_copying = true;
    cancel_copy.store(false);
    SetUiBusy(true);
    progress_bar->setRange(0, 100);
    progress_bar->setValue(0);
    progress_bar->setVisible(true);
    lbl_details->setText(tr("%1: подсчет файлов...").arg(op_label));

    QPointer<NandManagerDialog> safe_this(this);
    copy_thread = std::jthread([safe_this, src, dst, op_label,
                                on_finished = std::move(on_finished)](std::stop_token st) {
        namespace fs = std::filesystem;
        auto is_canceled = [&]() -> bool {
            return st.stop_requested() || !safe_this || safe_this->cancel_copy.load();
        };

        std::error_code ec;
        struct CopyEntry {
            fs::path rel;
            std::uint64_t size{0};
        };
        std::vector<fs::path> dirs;
        std::vector<CopyEntry> files;
        std::uint64_t total_bytes = 0;

        if (fs::exists(src, ec)) {
            for (const auto& entry : fs::recursive_directory_iterator(
                     src, fs::directory_options::skip_permission_denied, ec)) {
                if (is_canceled()) break;
                const fs::path rel = fs::relative(entry.path(), src, ec);
                if (ec) continue;
                if (entry.is_directory(ec)) {
                    dirs.push_back(rel);
                } else if (entry.is_regular_file(ec)) {
                    const std::uint64_t sz = entry.file_size(ec);
                    total_bytes += sz;
                    files.push_back({rel, sz});
                }
            }
        }

        bool ok = !is_canceled();
        QString err_msg;

        if (ok) {
            fs::create_directories(dst, ec);
            if (ec) {
                ok = false;
                err_msg = QString::fromStdString(ec.message());
            }
        }

        if (ok) {
            for (const auto& d : dirs) {
                if (is_canceled()) { ok = false; break; }
                fs::create_directories(dst / d, ec);
                if (ec) {
                    ok = false;
                    err_msg = QString::fromStdString(ec.message());
                    break;
                }
            }
        }

        std::uint64_t copied_bytes = 0;
        int last_pct = -1;
        auto last_emit = std::chrono::steady_clock::now();

        if (ok) {
            for (size_t i = 0; i < files.size(); ++i) {
                if (is_canceled()) {
                    ok = false;
                    err_msg = QStringLiteral("Operation canceled");
                    break;
                }
                const auto& f = files[i];
                const fs::path dst_file = dst / f.rel;
                fs::create_directories(dst_file.parent_path(), ec);
                fs::copy_file(src / f.rel, dst_file, fs::copy_options::overwrite_existing, ec);
                if (ec) {
                    ok = false;
                    err_msg = QString::fromStdString(ec.message());
                    break;
                }
                copied_bytes += f.size;
                const int pct = (total_bytes > 0)
                                    ? static_cast<int>((copied_bytes * 100) / total_bytes)
                                    : static_cast<int>(((i + 1) * 100) / std::max<size_t>(1, files.size()));
                const auto now = std::chrono::steady_clock::now();
                if (pct >= last_pct + 2 || i + 1 == files.size() ||
                    std::chrono::duration_cast<std::chrono::milliseconds>(now - last_emit).count() >= 150) {
                    last_pct = pct;
                    last_emit = now;
                    const double done_mb = static_cast<double>(copied_bytes) / (1024.0 * 1024.0);
                    const double tot_mb = static_cast<double>(total_bytes) / (1024.0 * 1024.0);
                    QMetaObject::invokeMethod(safe_this.data(), [safe_this, pct, op_label, done_mb, tot_mb]() {
                        if (!safe_this) return;
                        safe_this->progress_bar->setValue(std::clamp(pct, 0, 100));
                        safe_this->lbl_details->setText(
                            tr("%1: %2% (%3 / %4 МБ)")
                                .arg(op_label)
                                .arg(pct)
                                .arg(done_mb, 0, 'f', 1)
                                .arg(tot_mb, 0, 'f', 1));
                    }, Qt::QueuedConnection);
                }
            }
        }

        if (!safe_this) return;
        QMetaObject::invokeMethod(safe_this.data(), [safe_this, ok, err_msg, on_finished]() {
            if (!safe_this) return;
            safe_this->is_copying = false;
            safe_this->progress_bar->setVisible(false);
            safe_this->SetUiBusy(false);
            if (on_finished) {
                on_finished(ok, err_msg);
            }
        }, Qt::QueuedConnection);
    });
}

void NandManagerDialog::CalculateProfileDetails(NandProfileItem& item) {
    qint64 total_size = 0;
    int saves = 0;

    QDir dir(item.path);
    if (dir.exists()) {
        QDirIterator it(item.path, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            it.next();
            total_size += it.fileInfo().size();
        }

        QDir save_dir(dir.filePath(QStringLiteral("user/save/0000000000000000")));
        if (save_dir.exists()) {
            saves = save_dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot).size();
        }
    }

    item.size_bytes = total_size;
    item.save_count = saves;
}

void NandManagerDialog::RefreshProfiles() {
    profiles.clear();
    table->blockSignals(true);
    table->setRowCount(0);

    const QString active_name = QString::fromStdString(GetActiveNandProfileName());
    lbl_active_name->setText(
        QStringLiteral("%1 <b>%2</b>")
            .arg(tr("Текущий активный профиль:"),
                 active_name.isEmpty() ? QStringLiteral("Default") : active_name));

    // 1. Default NAND Profile
    const QString default_nand_path = QString::fromStdString(Common::FS::PathToUTF8String(
        Common::FS::GetEdenPath(Common::FS::EdenPath::EdenDir) / "nand"));

    NandProfileItem default_item{};
    default_item.name = tr("Default (Основной)");
    default_item.path = default_nand_path;
    default_item.is_default = true;
    default_item.is_active = (active_name.isEmpty() || active_name == QStringLiteral("Default"));
    CalculateProfileDetails(default_item);
    profiles.push_back(default_item);

    // 2. Custom NAND Profiles
    const QString profiles_dir = QString::fromStdString(Common::FS::PathToUTF8String(
        Common::FS::GetEdenPath(Common::FS::EdenPath::EdenDir) / "nand_profiles"));
    QDir pdir(profiles_dir);
    if (pdir.exists()) {
        const auto dirs = pdir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
        for (const auto& d : dirs) {
            NandProfileItem item{};
            item.name = d.fileName();
            item.path = d.absoluteFilePath();
            item.is_default = false;
            item.is_active = (active_name == item.name);
            CalculateProfileDetails(item);
            profiles.push_back(item);
        }
    }

    // Populate table
    for (size_t i = 0; i < profiles.size(); ++i) {
        const auto& p = profiles[i];
        int row = table->rowCount();
        table->insertRow(row);

        // Name
        auto* name_item = new QTableWidgetItem(p.name);
        name_item->setFlags(name_item->flags() & ~Qt::ItemIsEditable);
        name_item->setFont(QFont(font().family(), font().pointSize(), p.is_active ? QFont::Bold : QFont::Normal));
        if (p.is_active) name_item->setForeground(QColor(0, 210, 255));
        table->setItem(row, 0, name_item);

        // Status
        auto* status_item = new QTableWidgetItem(p.is_active ? tr("Активен") : tr("Доступен"));
        status_item->setTextAlignment(Qt::AlignCenter);
        status_item->setFlags(status_item->flags() & ~Qt::ItemIsEditable);
        if (p.is_active) status_item->setForeground(QColor(52, 211, 153));
        table->setItem(row, 1, status_item);

        // Size
        double mb = static_cast<double>(p.size_bytes) / (1024.0 * 1024.0);
        QString size_str = (mb >= 1024.0)
            ? tr("%1 ГБ").arg(mb / 1024.0, 0, 'f', 2)
            : tr("%1 МБ").arg(mb, 0, 'f', 1);
        auto* size_item = new QTableWidgetItem(size_str);
        size_item->setTextAlignment(Qt::AlignCenter);
        size_item->setFlags(size_item->flags() & ~Qt::ItemIsEditable);
        table->setItem(row, 2, size_item);

        // Saves count
        auto* saves_item = new QTableWidgetItem(tr("%1 игр").arg(p.save_count));
        saves_item->setTextAlignment(Qt::AlignCenter);
        saves_item->setFlags(saves_item->flags() & ~Qt::ItemIsEditable);
        table->setItem(row, 3, saves_item);
    }

    table->blockSignals(false);
    OnProfileSelected();
}

void NandManagerDialog::OnProfileSelected() {
    if (is_copying) return;
    int row = table->currentRow();
    if (row < 0 || row >= static_cast<int>(profiles.size())) {
        btn_set_active->setEnabled(false);
        btn_delete->setEnabled(false);
        btn_clone->setEnabled(false);
        btn_open_folder->setEnabled(false);
        btn_export->setEnabled(false);
        lbl_details->clear();
        return;
    }

    const auto& p = profiles[row];
    btn_set_active->setEnabled(!p.is_active);
    btn_delete->setEnabled(!p.is_default && !p.is_active);
    btn_clone->setEnabled(true);
    btn_open_folder->setEnabled(true);
    btn_export->setEnabled(true);

    lbl_details->setText(tr("Путь к профилю: <code>%1</code>").arg(p.path));
}

void NandManagerDialog::OnSetActive() {
    if (is_copying) return;
    int row = table->currentRow();
    if (row < 0 || row >= static_cast<int>(profiles.size())) return;

    if (system.IsPoweredOn()) {
        QMessageBox::warning(
            this, tr("Эмуляция активна"),
            tr("Для переключения активного профиля NAND необходимо предварительно остановить эмуляцию игры."));
        return;
    }

    const auto& p = profiles[row];
    const std::string new_active = p.is_default ? "Default" : p.name.toUtf8().toStdString();
    SetActiveNandProfileName(new_active);

    Common::FS::SetEdenPath(Common::FS::EdenPath::NANDDir,
                            std::filesystem::path(p.path.toStdU16String()));
    if (QtCommon::vfs) {
        system.GetFileSystemController().CreateFactories(*QtCommon::vfs);
    }
    UISettings::values.is_game_list_reload_pending.exchange(true);

    QMessageBox::information(
        this, tr("Профиль переключен"),
        tr("Профиль NAND «%1» успешно активирован!").arg(p.name));

    RefreshProfiles();
}

void NandManagerDialog::OnCreateProfile() {
    bool ok = false;
    QString name = QInputDialog::getText(
        this, tr("Создать профиль NAND"),
        tr("Введите название нового профиля (например: Clean, Modded, FW18):"),
        QLineEdit::Normal, QString{}, &ok);
    if (!ok || name.trimmed().isEmpty()) return;

    name = name.replace(QRegularExpression(QStringLiteral("[\\\\/:*?\"<>|]")), QStringLiteral("_")).trimmed();
    if (name.isEmpty() || name == QStringLiteral("Default")) {
        QMessageBox::warning(this, tr("Некорректное имя"), tr("Задайте другое имя профиля."));
        return;
    }

    const QString profiles_dir = QString::fromStdString(Common::FS::PathToUTF8String(
        Common::FS::GetEdenPath(Common::FS::EdenPath::EdenDir) / "nand_profiles"));
    const QString target_path = QDir(profiles_dir).filePath(name);

    if (QDir(target_path).exists()) {
        QMessageBox::warning(this, tr("Профиль уже существует"), tr("Профиль с таким именем уже создан."));
        return;
    }

    // Create standard directory tree
    QDir().mkpath(target_path + QStringLiteral("/system/save"));
    QDir().mkpath(target_path + QStringLiteral("/system/Contents/registered"));
    QDir().mkpath(target_path + QStringLiteral("/user/save/0000000000000000"));
    QDir().mkpath(target_path + QStringLiteral("/user/Contents/registered"));

    QMessageBox::information(this, tr("Профиль создан"), tr("Новый чистый профиль «%1» успешно создан!").arg(name));
    RefreshProfiles();
}

void NandManagerDialog::OnCloneProfile() {
    if (is_copying) return;
    int row = table->currentRow();
    if (row < 0 || row >= static_cast<int>(profiles.size())) return;
    const auto& src = profiles[row];

    bool ok = false;
    QString name = QInputDialog::getText(
        this, tr("Клонировать профиль"),
        tr("Введите название для копии профиля «%1»:").arg(src.name),
        QLineEdit::Normal, src.name + QStringLiteral("_Clone"), &ok);
    if (!ok || name.trimmed().isEmpty()) return;

    name = name.replace(QRegularExpression(QStringLiteral("[\\\\/:*?\"<>|]")), QStringLiteral("_")).trimmed();
    const QString profiles_dir = QString::fromStdString(Common::FS::PathToUTF8String(
        Common::FS::GetEdenPath(Common::FS::EdenPath::EdenDir) / "nand_profiles"));
    const QString target_path = QDir(profiles_dir).filePath(name);

    if (QDir(target_path).exists()) {
        QMessageBox::warning(this, tr("Профиль уже существует"), tr("Профиль с таким именем уже существует."));
        return;
    }

    StartAsyncCopy(
        std::filesystem::path(src.path.toStdU16String()),
        std::filesystem::path(target_path.toStdU16String()),
        tr("Клонирование «%1»").arg(name),
        [this, name](bool copy_ok, const QString& err_msg) {
            if (copy_ok) {
                QMessageBox::information(this, tr("Клонирование завершено"), tr("Профиль «%1» успешно склонирован!").arg(name));
            } else {
                QMessageBox::critical(this, tr("Ошибка"), tr("Не удалось скопировать данные: %1").arg(err_msg));
            }
            RefreshProfiles();
        });
}

void NandManagerDialog::OnDeleteProfile() {
    if (is_copying) return;
    int row = table->currentRow();
    if (row < 0 || row >= static_cast<int>(profiles.size())) return;
    const auto& p = profiles[row];

    if (p.is_default || p.is_active) {
        QMessageBox::warning(this, tr("Запрещено"), tr("Нельзя удалить основной или активный профиль NAND."));
        return;
    }

    auto ans = QMessageBox::question(
        this, tr("Удаление профиля"),
        tr("Вы действительно хотите БЕЗВОЗВРАТНО удалить профиль «%1» и все его сохранения/установленные игры?").arg(p.name),
        QMessageBox::Yes | QMessageBox::No);
    if (ans == QMessageBox::Yes) {
        std::error_code ec;
        std::filesystem::remove_all(std::filesystem::path(p.path.toStdU16String()), ec);
        RefreshProfiles();
    }
}

void NandManagerDialog::OnOpenFolder() {
    int row = table->currentRow();
    if (row < 0 || row >= static_cast<int>(profiles.size())) return;
    const auto& p = profiles[row];
    QDesktopServices::openUrl(QUrl::fromLocalFile(p.path));
}

void NandManagerDialog::OnExportBackup() {
    if (is_copying) return;
    int row = table->currentRow();
    if (row < 0 || row >= static_cast<int>(profiles.size())) return;
    const auto& p = profiles[row];

    const QString dest = QFileDialog::getExistingDirectory(this, tr("Выберите папку для сохранения копии профиля"));
    if (dest.isEmpty()) return;

    const QString out_dir = QDir(dest).filePath(QStringLiteral("NAND_Backup_%1").arg(p.name));
    StartAsyncCopy(
        std::filesystem::path(p.path.toStdU16String()),
        std::filesystem::path(out_dir.toStdU16String()),
        tr("Экспорт «%1»").arg(p.name),
        [this, out_dir](bool copy_ok, const QString& err_msg) {
            if (copy_ok) {
                QMessageBox::information(this, tr("Экспорт завершен"), tr("Резервная копия профиля успешно создана в:\n%1").arg(out_dir));
            } else {
                QMessageBox::critical(this, tr("Ошибка экспорта"), tr("Не удалось экспортировать: %1").arg(err_msg));
            }
        });
}

void NandManagerDialog::OnImportBackup() {
    if (is_copying) return;
    const QString src = QFileDialog::getExistingDirectory(this, tr("Выберите папку с резервной копией NAND"));
    if (src.isEmpty()) return;

    bool ok = false;
    QString name = QInputDialog::getText(
        this, tr("Импорт профиля"),
        tr("Введите имя для импортируемого профиля:"),
        QLineEdit::Normal, QFileInfo(src).fileName(), &ok);
    if (!ok || name.trimmed().isEmpty()) return;

    name = name.replace(QRegularExpression(QStringLiteral("[\\\\/:*?\"<>|]")), QStringLiteral("_")).trimmed();
    const QString profiles_dir = QString::fromStdString(Common::FS::PathToUTF8String(
        Common::FS::GetEdenPath(Common::FS::EdenPath::EdenDir) / "nand_profiles"));
    const QString target_path = QDir(profiles_dir).filePath(name);

    if (QDir(target_path).exists()) {
        QMessageBox::warning(this, tr("Профиль существует"), tr("Профиль с таким именем уже существует."));
        return;
    }

    StartAsyncCopy(
        std::filesystem::path(src.toStdU16String()),
        std::filesystem::path(target_path.toStdU16String()),
        tr("Импорт «%1»").arg(name),
        [this, name](bool copy_ok, const QString& err_msg) {
            if (copy_ok) {
                QMessageBox::information(this, tr("Импорт завершен"), tr("Профиль «%1» успешно импортирован!").arg(name));
            } else {
                QMessageBox::critical(this, tr("Ошибка"), tr("Не удалось скопировать данные: %1").arg(err_msg));
            }
            RefreshProfiles();
        });
}
