// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2019 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <atomic>
#include <filesystem>
#include <thread>
#include <QDir>
#include <QFileDialog>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QMetaObject>
#include <QPointer>
#include <QProgressDialog>
#include <QPushButton>
#include <QVBoxLayout>
#include "common/fs/fs.h"
#include "common/fs/path_util.h"
#include "common/settings.h"
#include "qt_common/config/uisettings.h"
#include "qt_common/qt_compat.h"
#include "qt_common/util/game.h"
#include "storm_switch/common/storm_lang.h"
#include "ui_configure_filesystem.h"
#include "storm_switch/configuration/configure_filesystem.h"

ConfigureFilesystem::ConfigureFilesystem(QWidget* parent)
    : QWidget(parent), ui(std::make_unique<Ui::ConfigureFilesystem>()) {
    ui->setupUi(this);

    // P0-22: External Content directories belong in Filesystem rather than General
    auto* ext_group = new QGroupBox(ui->scrollAreaWidgetContents);
    ext_group->setObjectName(QStringLiteral("fsExternalContentGroup"));
    auto* ext_vlay = new QVBoxLayout(ext_group);
    auto* ext_desc = new QLabel(ext_group);
    ext_desc->setObjectName(QStringLiteral("fsExternalDescLabel"));
    ext_desc->setWordWrap(true);
    auto* ext_list = new QListWidget(ext_group);
    ext_list->setObjectName(QStringLiteral("fsExternalContentList"));
    ext_list->setSelectionMode(QAbstractItemView::SingleSelection);
    ext_list->setMaximumHeight(130);
    auto* ext_btns = new QHBoxLayout();
    auto* add_btn = new QPushButton(ext_group);
    add_btn->setObjectName(QStringLiteral("fsAddExternalDirBtn"));
    auto* rem_btn = new QPushButton(ext_group);
    rem_btn->setObjectName(QStringLiteral("fsRemoveExternalDirBtn"));
    rem_btn->setEnabled(false);
    ext_btns->addWidget(add_btn);
    ext_btns->addWidget(rem_btn);
    ext_btns->addStretch(1);
    ext_vlay->addWidget(ext_desc);
    ext_vlay->addWidget(ext_list);
    ext_vlay->addLayout(ext_btns);
    ui->verticalLayout_3->addWidget(ext_group);

    connect(add_btn, &QPushButton::clicked, this, [this, ext_list]() {
        const QString dir_path = QFileDialog::getExistingDirectory(
            this,
            StormLang(QStringLiteral("Выберите папку внешнего контента..."),
                      QStringLiteral("Select External Content Directory...")),
            QString());
        if (dir_path.isEmpty()) return;
        QString norm = QDir::toNativeSeparators(dir_path);
        if (norm.back() != QDir::separator()) norm.append(QDir::separator());
        for (int i = 0; i < ext_list->count(); ++i) {
            if (ext_list->item(i)->text() == norm) {
                QMessageBox::information(
                    this,
                    StormLang(QStringLiteral("Каталог уже добавлен"), QStringLiteral("Directory Already Added")),
                    StormLang(QStringLiteral("Этот каталог уже присутствует в списке."),
                              QStringLiteral("This directory is already in the list.")));
                return;
            }
        }
        ext_list->addItem(norm);
    });
    connect(rem_btn, &QPushButton::clicked, this, [ext_list]() {
        auto sel = ext_list->selectedItems();
        if (!sel.isEmpty()) qDeleteAll(sel);
    });
    connect(ext_list, &QListWidget::itemSelectionChanged, this, [ext_list, rem_btn]() {
        rem_btn->setEnabled(!ext_list->selectedItems().isEmpty());
    });

    SetConfiguration();
    RetranslateUI();

    connect(ui->nand_directory_button, &QToolButton::pressed, this,
            [this] { SetDirectory(DirectoryTarget::NAND, ui->nand_directory_edit); });
    connect(ui->sdmc_directory_button, &QToolButton::pressed, this,
            [this] { SetDirectory(DirectoryTarget::SD, ui->sdmc_directory_edit); });
    connect(ui->save_directory_button, &QToolButton::pressed, this, [this] { SetSaveDirectory(); });
    connect(ui->gamecard_path_button, &QToolButton::pressed, this,
            [this] { SetDirectory(DirectoryTarget::Gamecard, ui->gamecard_path_edit); });
    connect(ui->dump_path_button, &QToolButton::pressed, this,
            [this] { SetDirectory(DirectoryTarget::Dump, ui->dump_path_edit); });
    connect(ui->load_path_button, &QToolButton::pressed, this,
            [this] { SetDirectory(DirectoryTarget::Load, ui->load_path_edit); });

    connect(ui->reset_game_list_cache, &QPushButton::pressed, this,
            &ConfigureFilesystem::ResetMetadata);

    connect(ui->gamecard_inserted, &QCheckBox::STATE_CHANGED, this,
            &ConfigureFilesystem::UpdateEnabledControls);
    connect(ui->gamecard_current_game, &QCheckBox::STATE_CHANGED, this,
            &ConfigureFilesystem::UpdateEnabledControls);
}

ConfigureFilesystem::~ConfigureFilesystem() {
    CancelSaveMigration();
}

void ConfigureFilesystem::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) {
        RetranslateUI();
    }

    QWidget::changeEvent(event);
}

void ConfigureFilesystem::SetConfiguration() {
    ui->nand_directory_edit->setText(
        QString::fromStdString(Common::FS::GetEdenPathString(Common::FS::EdenPath::NANDDir)));
    ui->sdmc_directory_edit->setText(
        QString::fromStdString(Common::FS::GetEdenPathString(Common::FS::EdenPath::SDMCDir)));
    ui->save_directory_edit->setText(
        QString::fromStdString(Common::FS::GetEdenPathString(Common::FS::EdenPath::SaveDir)));
    ui->gamecard_path_edit->setText(
        QString::fromStdString(Settings::values.gamecard_path.GetValue()));
    ui->dump_path_edit->setText(
        QString::fromStdString(Common::FS::GetEdenPathString(Common::FS::EdenPath::DumpDir)));
    ui->load_path_edit->setText(
        QString::fromStdString(Common::FS::GetEdenPathString(Common::FS::EdenPath::LoadDir)));

    ui->gamecard_inserted->setChecked(Settings::values.gamecard_inserted.GetValue());
    ui->gamecard_current_game->setChecked(Settings::values.gamecard_current_game.GetValue());
    ui->dump_exefs->setChecked(Settings::values.dump_exefs.GetValue());
    ui->dump_nso->setChecked(Settings::values.dump_nso.GetValue());

    ui->cache_game_list->setChecked(UISettings::values.cache_game_list.GetValue());

    if (auto* ext_list = findChild<QListWidget*>(QStringLiteral("fsExternalContentList"))) {
        ext_list->clear();
        for (const auto& dir : Settings::values.external_content_dirs) {
            ext_list->addItem(QString::fromStdString(dir));
        }
    }

    UpdateEnabledControls();
}

void ConfigureFilesystem::ApplyConfiguration() {
    Common::FS::SetEdenPath(Common::FS::EdenPath::NANDDir,
                            ui->nand_directory_edit->text().toStdString());
    Common::FS::SetEdenPath(Common::FS::EdenPath::SDMCDir,
                            ui->sdmc_directory_edit->text().toStdString());
    Common::FS::SetEdenPath(Common::FS::EdenPath::SaveDir,
                            ui->save_directory_edit->text().toStdString());
    Common::FS::SetEdenPath(Common::FS::EdenPath::DumpDir,
                            ui->dump_path_edit->text().toStdString());
    Common::FS::SetEdenPath(Common::FS::EdenPath::LoadDir,
                            ui->load_path_edit->text().toStdString());

    Settings::values.gamecard_inserted = ui->gamecard_inserted->isChecked();
    Settings::values.gamecard_current_game = ui->gamecard_current_game->isChecked();
    Settings::values.dump_exefs = ui->dump_exefs->isChecked();
    Settings::values.dump_nso = ui->dump_nso->isChecked();

    UISettings::values.cache_game_list = ui->cache_game_list->isChecked();

    if (auto* ext_list = findChild<QListWidget*>(QStringLiteral("fsExternalContentList"))) {
        std::vector<std::string> new_dirs;
        new_dirs.reserve(ext_list->count());
        for (int i = 0; i < ext_list->count(); ++i) {
            new_dirs.push_back(ext_list->item(i)->text().toStdString());
        }
        if (new_dirs != Settings::values.external_content_dirs) {
            Settings::values.external_content_dirs = std::move(new_dirs);
            UISettings::values.is_game_list_reload_pending = true;
            if (QWidget* win = window()) {
                QMetaObject::invokeMethod(win, "ExternalContentDirsChanged");
            }
        }
    }
}

void ConfigureFilesystem::SetDirectory(DirectoryTarget target, QLineEdit* edit) {
    QString caption;

    switch (target) {
    case DirectoryTarget::NAND:
        caption = tr("Select Emulated NAND Directory...");
        break;
    case DirectoryTarget::SD:
        caption = tr("Select Emulated SD Directory...");
        break;
    case DirectoryTarget::Save:
        caption = tr("Select Save Data Directory...");
        break;
    case DirectoryTarget::Gamecard:
        caption = tr("Select Gamecard Path...");
        break;
    case DirectoryTarget::Dump:
        caption = tr("Select Dump Directory...");
        break;
    case DirectoryTarget::Load:
        caption = tr("Select Mod Load Directory...");
        break;
    }

    QString str;
    if (target == DirectoryTarget::Gamecard) {
        str = QFileDialog::getOpenFileName(this, caption, QFileInfo(edit->text()).dir().path(),
                                           QStringLiteral("NX Gamecard (*.xci *.xcz)"));
    } else {
        str = QFileDialog::getExistingDirectory(this, caption, edit->text());
    }

    if (str.isNull() || str.isEmpty()) {
        return;
    }

    if (str.back() != QChar::fromLatin1('/')) {
        str.append(QChar::fromLatin1('/'));
    }

    edit->setText(str);
}

void ConfigureFilesystem::SetSaveDirectory() {
    if (m_migrating_saves) {
        return;
    }

    const QString current_path = ui->save_directory_edit->text();
    const QString nand_path = ui->nand_directory_edit->text();

    QMessageBox msgBox(this);
    msgBox.setWindowTitle(tr("Save Data Directory"));
    msgBox.setText(tr("Choose an action for the save data directory:"));

    QPushButton* customButton = msgBox.addButton(tr("Set Custom Path"), QMessageBox::ActionRole);
    QPushButton* resetButton = msgBox.addButton(tr("Reset to NAND"), QMessageBox::ActionRole);
    msgBox.addButton(QMessageBox::Cancel);

    msgBox.exec();

    if (msgBox.clickedButton() == customButton) {
        QString new_path = QFileDialog::getExistingDirectory(
            this, tr("Select Save Data Directory..."), current_path);

        if (new_path.isNull() || new_path.isEmpty()) {
            return;
        }

        if (new_path.back() != QChar::fromLatin1('/')) {
            new_path.append(QChar::fromLatin1('/'));
        }

        if (new_path != current_path) {
            PromptSaveMigration(current_path, new_path);
            ui->save_directory_edit->setText(new_path);
        }
    } else if (msgBox.clickedButton() == resetButton) {
        if (current_path != nand_path) {
            PromptSaveMigration(current_path, nand_path);
            ui->save_directory_edit->setText(nand_path);
        }
    }
}

void ConfigureFilesystem::PromptSaveMigration(const QString& from_path, const QString& to_path) {
    namespace fs = std::filesystem;

    const fs::path source_save_dir = fs::path(from_path.toStdString()) / "user" / "save";
    const fs::path dest_save_dir = fs::path(to_path.toStdString()) / "user" / "save";

    std::error_code ec;

    bool source_has_saves = false;
    if (Common::FS::Exists(source_save_dir)) {
        bool source_empty = fs::is_empty(source_save_dir, ec);
        source_has_saves = !ec && !source_empty;
    }

    // Check if destination already has saves
    bool dest_has_saves = false;
    if (Common::FS::Exists(dest_save_dir)) {
        bool dest_empty = fs::is_empty(dest_save_dir, ec);
        dest_has_saves = !ec && !dest_empty;
    }

    if (!source_has_saves) {
        return;
    }

    QString message;
    if (dest_has_saves) {
        message = tr("Save data exists in both the old and new locations.\n\n"
                     "Old: %1\n"
                     "New: %2\n\n"
                     "Would you like to migrate saves from the old location?\n"
                     "WARNING: This will overwrite any conflicting saves in the new location!")
                      .arg(QString::fromStdString(source_save_dir.string()))
                      .arg(QString::fromStdString(dest_save_dir.string()));
    } else {
        message = tr("Would you like to migrate your save data to the new location?\n\n"
                     "From: %1\n"
                     "To: %2")
                      .arg(QString::fromStdString(source_save_dir.string()))
                      .arg(QString::fromStdString(dest_save_dir.string()));
    }

    QMessageBox::StandardButton reply =
        QMessageBox::question(this, tr("Migrate Save Data"), message,
                              QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);

    if (reply != QMessageBox::Yes) {
        return;
    }

    if (m_migrating_saves) {
        return;
    }

    if (!Common::FS::Exists(dest_save_dir)) {
        if (!Common::FS::CreateDirs(dest_save_dir)) {
            QMessageBox::warning(this, tr("Migration Failed"),
                                 tr("Failed to create destination directory."));
            return;
        }
    }

    if (m_migration_thread.joinable()) {
        m_migration_thread.join();
    }

    m_migrating_saves = true;
    ui->save_directory_button->setEnabled(false);

    auto* progress = new QProgressDialog(tr("Migrating save data..."), tr("Cancel"), 0, 0, this);
    progress->setWindowModality(Qt::WindowModal);
    progress->setMinimumDuration(0);
    progress->setAutoClose(false);
    progress->setAutoReset(false);
    m_migration_progress = progress;

    auto cancel_flag = std::make_shared<std::atomic<bool>>(false);
    m_migration_cancelled = cancel_flag;

    QObject::connect(progress, &QProgressDialog::canceled, this, [cancel_flag, progress]() {
        cancel_flag->store(true, std::memory_order_release);
        progress->setLabelText(tr("Cancelling save data migration..."));
        progress->setCancelButton(nullptr);
    });
    progress->show();

    QPointer<ConfigureFilesystem> self(this);
    m_migration_thread = std::jthread([this, self, source_save_dir, dest_save_dir, cancel_flag]() {
        std::error_code copy_ec;
        std::error_code iter_ec;
        fs::recursive_directory_iterator it(source_save_dir, iter_ec);
        fs::recursive_directory_iterator end;
        if (iter_ec) {
            copy_ec = iter_ec;
        } else {
            for (; it != end && !cancel_flag->load(std::memory_order_acquire);
                 it.increment(iter_ec)) {
                if (iter_ec) {
                    copy_ec = iter_ec;
                    break;
                }
                const fs::path rel = fs::relative(it->path(), source_save_dir, iter_ec);
                if (iter_ec) {
                    copy_ec = iter_ec;
                    break;
                }
                const fs::path target = dest_save_dir / rel;
                if (it->is_directory(iter_ec)) {
                    fs::create_directories(target, iter_ec);
                } else if (it->is_regular_file(iter_ec)) {
                    fs::create_directories(target.parent_path(), iter_ec);
                    if (!iter_ec) {
                        fs::copy_file(it->path(), target, fs::copy_options::overwrite_existing,
                                      iter_ec);
                    }
                }
                if (iter_ec) {
                    copy_ec = iter_ec;
                    break;
                }
            }
        }
        const bool was_cancelled = cancel_flag->load(std::memory_order_acquire);
        QMetaObject::invokeMethod(
            this,
            [self, source_save_dir, copy_ec, was_cancelled]() {
                if (!self) {
                    return;
                }
                self->OnSaveMigrationFinished(source_save_dir, copy_ec, was_cancelled);
            },
            Qt::QueuedConnection);
    });
}

void ConfigureFilesystem::OnSaveMigrationFinished(const std::filesystem::path& source_save_dir,
                                                  std::error_code copy_ec, bool was_cancelled) {
    if (m_migration_thread.joinable()) {
        m_migration_thread.join();
    }
    if (m_migration_progress) {
        m_migration_progress->disconnect(this);
        m_migration_progress->close();
        m_migration_progress->deleteLater();
        m_migration_progress = nullptr;
    }
    m_migration_cancelled.reset();
    m_migrating_saves = false;
    ui->save_directory_button->setEnabled(true);

    if (was_cancelled) {
        return;
    }

    if (copy_ec) {
        QMessageBox::warning(
            this, tr("Migration Failed"),
            tr("Failed to migrate save data:\n%1").arg(QString::fromStdString(copy_ec.message())));
        return;
    }

    QMessageBox::StandardButton deleteReply =
        QMessageBox::question(this, tr("Migration Complete"),
                              tr("Save data has been migrated successfully.\n\n"
                                 "Would you like to delete the old save data?"),
                              QMessageBox::Yes | QMessageBox::No, QMessageBox::No);

    if (deleteReply == QMessageBox::Yes) {
        Common::FS::RemoveDirRecursively(source_save_dir);
    }
}

void ConfigureFilesystem::CancelSaveMigration() {
    if (m_migration_cancelled) {
        m_migration_cancelled->store(true, std::memory_order_release);
    }
    if (m_migration_thread.joinable()) {
        m_migration_thread.request_stop();
        m_migration_thread.join();
    }
    if (m_migration_progress) {
        m_migration_progress->disconnect(this);
        m_migration_progress->close();
        m_migration_progress->deleteLater();
        m_migration_progress = nullptr;
    }
    m_migration_cancelled.reset();
    m_migrating_saves = false;
}

void ConfigureFilesystem::ResetMetadata() {
    QtCommon::Game::ResetMetadata();
}

void ConfigureFilesystem::UpdateEnabledControls() {
    ui->gamecard_current_game->setEnabled(ui->gamecard_inserted->isChecked());
    ui->gamecard_path_edit->setEnabled(ui->gamecard_inserted->isChecked() &&
                                       !ui->gamecard_current_game->isChecked());
    ui->gamecard_path_button->setEnabled(ui->gamecard_inserted->isChecked() &&
                                         !ui->gamecard_current_game->isChecked());
}

void ConfigureFilesystem::RetranslateUI() {
    ui->retranslateUi(this);
    if (auto* gb = findChild<QGroupBox*>(QStringLiteral("fsExternalContentGroup"))) {
        gb->setTitle(StormLang(QStringLiteral("Внешний контент"), QStringLiteral("External Content"),
                               QStringLiteral("Externe Inhalte"), QStringLiteral("Contenu externe"),
                               QStringLiteral("外部内容"), QStringLiteral("外部コンテンツ")));
    }
    if (auto* lbl = findChild<QLabel*>(QStringLiteral("fsExternalDescLabel"))) {
        lbl->setText(StormLang(
            QStringLiteral("Добавьте каталоги для сканирования DLC и обновлений без установки в NAND"),
            QStringLiteral("Add directories to scan for DLCs and Updates without installing to NAND")));
    }
    if (auto* btn = findChild<QPushButton*>(QStringLiteral("fsAddExternalDirBtn"))) {
        btn->setText(StormLang(QStringLiteral("Добавить папку"), QStringLiteral("Add Directory")));
    }
    if (auto* btn = findChild<QPushButton*>(QStringLiteral("fsRemoveExternalDirBtn"))) {
        btn->setText(StormLang(QStringLiteral("Удалить выбранную"), QStringLiteral("Remove Selected")));
    }
}
