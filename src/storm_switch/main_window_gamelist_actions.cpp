// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "storm_switch/main_window_internal.h"

// These are wrappers to avoid the calls to CreateDirectory and CreateFile because of the Windows
// defines.
static FileSys::VirtualDir VfsFilesystemCreateDirectoryWrapper(const std::string& path,
                                                               FileSys::OpenMode mode) {
    return QtCommon::vfs->CreateDirectory(path, mode);
}

static FileSys::VirtualFile VfsDirectoryCreateFileWrapper(const FileSys::VirtualDir& dir,
                                                          const std::string& path) {
    return dir->CreateFile(path);
}

void MainWindow::OnGameListOpenFolder(u64 program_id, GameListOpenTarget target,
                                      const std::string& game_path) {
    std::filesystem::path path;
    QString open_target;

    const auto [user_save_size, device_save_size] = [&game_path, &program_id] {
        const FileSys::PatchManager pm{program_id, QtCommon::system->GetFileSystemController(),
                                       QtCommon::system->GetContentProvider()};
        const auto control = pm.GetControlMetadata().first;
        if (control != nullptr) {
            return std::make_pair(control->GetDefaultNormalSaveSize(),
                                  control->GetDeviceSaveDataSize());
        } else {
            const auto file = Core::GetGameFileFromPath(QtCommon::vfs, game_path);
            const auto loader = Loader::GetLoader(*QtCommon::system, file);

            FileSys::NACP nacp{};
            loader->ReadControlData(nacp);
            return std::make_pair(nacp.GetDefaultNormalSaveSize(), nacp.GetDeviceSaveDataSize());
        }
    }();

    const bool has_user_save{user_save_size > 0};
    const bool has_device_save{device_save_size > 0};

    ASSERT_MSG(has_user_save != has_device_save, "Game uses both user and device savedata?");

    switch (target) {
    case GameListOpenTarget::SaveData: {
        open_target = tr("Save Data");
        const auto save_dir = Common::FS::GetEdenPath(Common::FS::EdenPath::SaveDir);
        auto vfs_save_dir = QtCommon::vfs->OpenDirectory(Common::FS::PathToUTF8String(save_dir),
                                                         FileSys::OpenMode::Read);

        if (has_user_save) {
            // User save data
            const auto user_id = GetProfileID();
            assert(user_id);

            const auto user_save_data_path = FileSys::SaveDataFactory::GetFullPath(
                {}, vfs_save_dir, FileSys::SaveDataSpaceId::User, FileSys::SaveDataType::Account,
                program_id, user_id->AsU128(), 0);

            path = Common::FS::ConcatPathSafe(save_dir, user_save_data_path);
        } else {
            // Device save data
            const auto device_save_data_path = FileSys::SaveDataFactory::GetFullPath(
                {}, vfs_save_dir, FileSys::SaveDataSpaceId::User, FileSys::SaveDataType::Account,
                program_id, {}, 0);

            path = Common::FS::ConcatPathSafe(save_dir, device_save_data_path);
        }

        if (!Common::FS::CreateDirs(path)) {
            LOG_ERROR(Frontend, "Unable to create the directories for save data");
        }

        break;
    }
    case GameListOpenTarget::ModData: {
        open_target = tr("Mod Data");
        path = Common::FS::GetEdenPath(Common::FS::EdenPath::LoadDir) /
               fmt::format("{:016X}", program_id);
        break;
    }
    default:
        LOG_WARNING(Frontend, "Unimplemented GameListOpenTarget");
        return;
    }

    const QString qpath = QString::fromStdString(Common::FS::PathToUTF8String(path));
    const QDir dir(qpath);
    if (!dir.exists()) {
        QMessageBox::warning(this, tr("Error Opening %1 Folder").arg(open_target),
                             tr("Folder does not exist!"));
        return;
    }
    LOG_INFO(Frontend, "Opening {} path for program_id={:016x}", open_target.toStdString(),
             program_id);
    QDesktopServices::openUrl(QUrl::fromLocalFile(qpath));
}

static bool RomFSRawCopy(size_t total_size, size_t& read_size, QProgressDialog& dialog,
                         const FileSys::VirtualDir& src, const FileSys::VirtualDir& dest,
                         bool full) {
    if (src == nullptr || dest == nullptr || !src->IsReadable() || !dest->IsWritable())
        return false;
    if (dialog.wasCanceled())
        return false;

    std::vector<u8> buffer(CopyBufferSize);
    auto last_timestamp = std::chrono::steady_clock::now();

    const auto QtRawCopy = [&](const FileSys::VirtualFile& src_file,
                               const FileSys::VirtualFile& dest_file) {
        if (src_file == nullptr || dest_file == nullptr) {
            return false;
        }
        if (!dest_file->Resize(src_file->GetSize())) {
            return false;
        }

        for (std::size_t i = 0; i < src_file->GetSize(); i += buffer.size()) {
            if (dialog.wasCanceled()) {
                dest_file->Resize(0);
                return false;
            }

            using namespace std::literals::chrono_literals;
            const auto new_timestamp = std::chrono::steady_clock::now();

            if ((new_timestamp - last_timestamp) > 33ms) {
                last_timestamp = new_timestamp;
                dialog.setValue(
                    static_cast<int>((std::min)(read_size, total_size) * 100 / total_size));
                QCoreApplication::processEvents();
            }

            const auto read = src_file->Read(buffer.data(), buffer.size(), i);
            dest_file->Write(buffer.data(), read, i);

            read_size += read;
        }

        return true;
    };

    if (full) {
        for (const auto& file : src->GetFiles()) {
            const auto out = VfsDirectoryCreateFileWrapper(dest, file->GetName());
            if (!QtRawCopy(file, out))
                return false;
        }
    }

    for (const auto& dir : src->GetSubdirectories()) {
        const auto out = dest->CreateSubdirectory(dir->GetName());
        if (!RomFSRawCopy(total_size, read_size, dialog, dir, out, full))
            return false;
    }

    return true;
}

// TODO(crueter): All this can be transfered to qt_common
// Aldoe I need to decide re: message boxes for QML
// translations_common? strings_common? qt_strings? who knows
void MainWindow::OnGameListRemoveInstalledEntry(u64 program_id,
                                                QtCommon::Game::InstalledEntryType type) {
    const QString entry_question = [type] {
        switch (type) {
        case QtCommon::Game::InstalledEntryType::Game:
            return tr("Remove Installed Game Contents?");
        case QtCommon::Game::InstalledEntryType::Update:
            return tr("Remove Installed Game Update?");
        case QtCommon::Game::InstalledEntryType::AddOnContent:
            return tr("Remove Installed Game DLC?");
        default:
            return tr("Remove Installed Game Entry?");
        }
    }();

    if (!question(this, tr("Removing"), entry_question,
                  QMessageBox::Yes | QMessageBox::No, QMessageBox::No)) {
        return;
    }

    // TODO(crueter): Move removal dispatch to QtCommon (game list refreshes in background below)
    switch (type) {
    case QtCommon::Game::InstalledEntryType::Game:
        QtCommon::Game::RemoveBaseContent(program_id, type);
        [[fallthrough]];
    case QtCommon::Game::InstalledEntryType::Update:
        QtCommon::Game::RemoveUpdateContent(program_id, type);
        if (type != QtCommon::Game::InstalledEntryType::Game) {
            break;
        }
        [[fallthrough]];
    case QtCommon::Game::InstalledEntryType::AddOnContent:
        QtCommon::Game::RemoveAddOnContent(program_id, type);
        break;
    }
    if (type != QtCommon::Game::InstalledEntryType::Game) {
        if (!game_list->RefreshTitle(program_id, true)) {
            game_list->CancelPopulate();
            QtCommon::Game::ResetMetadata(false);
            game_list->SchedulePopulateAsync();
        }
        return;
    }
    game_list->CancelPopulate();
    GameCoverLoader::Instance().Clear();
    QtCommon::Game::ResetMetadata(false);
    game_list->SchedulePopulateAsync();
}

void MainWindow::OnGameListRemoveFile(u64 program_id, QtCommon::Game::GameListRemoveTarget target,
                                      const std::string& game_path) {
    const QString question = [target] {
        switch (target) {
        case QtCommon::Game::GameListRemoveTarget::GlShaderCache:
            return tr("Delete OpenGL Transferable Shader Cache?");
        case QtCommon::Game::GameListRemoveTarget::VkShaderCache:
            return tr("Delete Vulkan Transferable Shader Cache?");
        case QtCommon::Game::GameListRemoveTarget::AllShaderCache:
            return tr("Delete All Transferable Shader Caches?");
        case QtCommon::Game::GameListRemoveTarget::CustomConfiguration:
            return tr("Delete Custom Game Configuration?");
        case QtCommon::Game::GameListRemoveTarget::CacheStorage:
            return tr("Delete Cache Storage?");
        default:
            return QString{};
        }
    }();

    if (!MainWindow::question(this, tr("File Removing"),
                              question, QMessageBox::Yes | QMessageBox::No,
                              QMessageBox::No)) {
        return;
    }

    switch (target) {
    case QtCommon::Game::GameListRemoveTarget::VkShaderCache:
        QtCommon::Game::RemoveVulkanDriverPipelineCache(program_id);
        [[fallthrough]];
    case QtCommon::Game::GameListRemoveTarget::GlShaderCache:
        QtCommon::Game::RemoveTransferableShaderCache(program_id, target);
        break;
    case QtCommon::Game::GameListRemoveTarget::AllShaderCache:
        QtCommon::Game::RemoveAllTransferableShaderCaches(program_id);
        break;
    case QtCommon::Game::GameListRemoveTarget::CustomConfiguration:
        QtCommon::Game::RemoveCustomConfiguration(program_id, game_path);
        game_list->RefreshTitle(program_id, false);
        break;
    case QtCommon::Game::GameListRemoveTarget::CacheStorage:
        QtCommon::Game::RemoveCacheStorage(program_id);
        break;
    }
}

void MainWindow::OnGameListSetPlayTime(u64 program_id) {
    const u64 current_play_time = play_time_manager->GetPlayTime(program_id);

    SetPlayTimeDialog dialog(this, current_play_time);

    if (dialog.exec() == QDialog::Accepted) {
        const u64 total_seconds = dialog.GetTotalSeconds();
        play_time_manager->SetPlayTime(program_id, total_seconds);
        if (!game_list->RefreshTitle(program_id, false)) {
            game_list->SchedulePopulateAsync();
        }
    }
}

void MainWindow::OnGameListRemovePlayTimeData(u64 program_id) {
    if (QMessageBox::question(this, tr("Remove Play Time Data"), tr("Reset play time?"),
                              QMessageBox::Yes | QMessageBox::No,
                              QMessageBox::No) != QMessageBox::Yes) {
        return;
    }

    play_time_manager->ResetProgramPlayTime(program_id);
    if (!game_list->RefreshTitle(program_id, false)) {
        game_list->SchedulePopulateAsync();
    }
}

void MainWindow::OnGameListDumpRomFS(u64 program_id, const std::string& game_path,
                                     DumpRomFSTarget target) {
    const auto failed = [this] {
        QMessageBox::warning(this, tr("RomFS Extraction Failed!"),
                             tr("There was an error copying the RomFS files or the user "
                                "cancelled the operation."));
    };

    const auto loader = Loader::GetLoader(
        *QtCommon::system, QtCommon::vfs->OpenFile(game_path, FileSys::OpenMode::Read));
    if (loader == nullptr) {
        failed();
        return;
    }

    FileSys::VirtualFile packed_update_raw{};
    loader->ReadUpdateRaw(packed_update_raw);

    const auto& installed = QtCommon::system->GetContentProvider();

    u64 title_id{};
    u8 raw_type{};
    if (!SelectRomFSDumpTarget(installed, program_id, &title_id, &raw_type)) {
        failed();
        return;
    }

    const auto type = static_cast<FileSys::ContentRecordType>(raw_type);
    const auto base_nca = installed.GetEntry(title_id, type);
    if (!base_nca) {
        failed();
        return;
    }

    const FileSys::NCA update_nca{packed_update_raw, nullptr};
    if (type != FileSys::ContentRecordType::Program ||
        update_nca.GetStatus() != Loader::ResultStatus::ErrorMissingBKTRBaseRomFS ||
        update_nca.GetTitleId() != FileSys::GetUpdateTitleID(title_id)) {
        packed_update_raw = {};
    }

    const auto base_romfs = base_nca->GetRomFS();
    const auto dump_dir =
        target == DumpRomFSTarget::Normal
            ? Common::FS::GetEdenPath(Common::FS::EdenPath::DumpDir)
            : Common::FS::GetEdenPath(Common::FS::EdenPath::SDMCDir) / "atmosphere" / "contents";
    const auto romfs_dir = fmt::format("{:016X}/romfs", title_id);

    const auto path = Common::FS::PathToUTF8String(dump_dir / romfs_dir);

    const FileSys::PatchManager pm{title_id, QtCommon::system->GetFileSystemController(),
                                   installed};
    auto romfs = pm.PatchRomFS(base_nca.get(), base_romfs, type, packed_update_raw, false);

    const auto out = VfsFilesystemCreateDirectoryWrapper(path, FileSys::OpenMode::ReadWrite);

    if (out == nullptr) {
        failed();
        QtCommon::vfs->DeleteDirectory(path);
        return;
    }

    bool ok = false;
    const QStringList selections{tr("Full"), tr("Skeleton")};
    const auto res = QInputDialog::getItem(
        this, tr("Select RomFS Dump Mode"),
        tr("Please select the how you would like the RomFS dumped.<br>Full will copy all of the "
           "files into the new directory while <br>skeleton will only create the directory "
           "structure."),
        selections, 0, false, &ok);
    if (!ok) {
        failed();
        QtCommon::vfs->DeleteDirectory(path);
        return;
    }

    const auto extracted = FileSys::ExtractRomFS(romfs);
    if (extracted == nullptr) {
        failed();
        return;
    }

    const auto full = res == selections.constFirst();

    // The expected required space is the size of the RomFS + 1 GiB
    const auto minimum_free_space = romfs->GetSize() + 0x40000000;

    if (full && Common::FS::GetFreeSpaceSize(path) < minimum_free_space) {
        QMessageBox::warning(this, tr("RomFS Extraction Failed!"),
                             tr("There is not enough free space at %1 to extract the RomFS. Please "
                                "free up space or select a different dump directory at "
                                "Emulation > Configure > System > Filesystem > Dump Root")
                                 .arg(QString::fromStdString(path)));
        return;
    }

    QProgressDialog progress(tr("Extracting RomFS..."), tr("Cancel"), 0, 100, this);
    progress.setWindowModality(Qt::WindowModal);
    progress.setMinimumDuration(100);
    progress.setAutoClose(false);
    progress.setAutoReset(false);

    size_t read_size = 0;

    if (RomFSRawCopy(romfs->GetSize(), read_size, progress, extracted, out, full)) {
        progress.close();
        QMessageBox::information(this, tr("RomFS Extraction Succeeded!"),
                                 tr("The operation completed successfully."));
        QDesktopServices::openUrl(QUrl::fromLocalFile(QString::fromStdString(path)));
    } else {
        progress.close();
        failed();
        QtCommon::vfs->DeleteDirectory(path);
    }
}

// END
void MainWindow::OnGameListVerifyIntegrity(const std::string& game_path) {
    QtCommon::Content::VerifyGameContents(game_path);
}

void MainWindow::OnGameListCopyTID(u64 program_id) {
    QClipboard* clipboard = QGuiApplication::clipboard();
    clipboard->setText(QString::fromStdString(fmt::format("{:016X}", program_id)));
}

void MainWindow::OnGameListCreateShortcut(u64 program_id, const std::string& game_path,
                                          const QtCommon::Game::ShortcutTarget target) {
    // Create shortcu
    std::string arguments = fmt::format("-g \"{:s}\"", game_path);

    QtCommon::Game::CreateShortcut(game_path, program_id, "", target, arguments, true);
}

void MainWindow::OnGameListOpenDirectory(const QString& directory) {
    // TODO(crueter): QtCommon
    std::filesystem::path fs_path;
    if (directory == QStringLiteral("SDMC")) {
        fs_path =
            Common::FS::GetEdenPath(Common::FS::EdenPath::SDMCDir) / "Nintendo/Contents/registered";
    } else if (directory == QStringLiteral("UserNAND")) {
        fs_path =
            Common::FS::GetEdenPath(Common::FS::EdenPath::NANDDir) / "user/Contents/registered";
    } else if (directory == QStringLiteral("SysNAND")) {
        fs_path =
            Common::FS::GetEdenPath(Common::FS::EdenPath::NANDDir) / "system/Contents/registered";
    } else {
        fs_path = directory.toStdString();
    }

    const auto qt_path = QString::fromStdString(Common::FS::PathToUTF8String(fs_path));

    if (!Common::FS::IsDir(fs_path)) {
        QMessageBox::critical(this, tr("Error Opening %1").arg(qt_path),
                              tr("Folder does not exist!"));
        return;
    }

    QDesktopServices::openUrl(QUrl::fromLocalFile(qt_path));
}

void MainWindow::OnGameListAddDirectory() {
    const QString dir_path = QFileDialog::getExistingDirectory(this, tr("Select Directory"));
    if (dir_path.isEmpty()) {
        return;
    }

    const QString clean_path = QDir::cleanPath(dir_path);
    const std::string path_str = clean_path.toStdString();

    const auto it = std::find_if(UISettings::values.game_dirs.begin(),
                                 UISettings::values.game_dirs.end(),
                                 [&](const UISettings::GameDir& d) {
                                     return QDir::cleanPath(QString::fromStdString(d.path)).compare(clean_path, Qt::CaseInsensitive) == 0;
                                 });
    if (it == UISettings::values.game_dirs.end()) {
        UISettings::GameDir game_dir{path_str, true, true};
        UISettings::values.game_dirs.append(game_dir);
    } else {
        it->expanded = true;
        it->deep_scan = true;
    }
    game_list->SchedulePopulateAsync();
    OnSaveConfig();
}

void MainWindow::OnGameListShowList(bool show) {
    if (emulation_running && ui->action_Single_Window_Mode->isChecked())
        return;
    game_list->setVisible(show);
    game_list_placeholder->setVisible(!show);
};

void MainWindow::OnGameListOpenPerGameProperties(const std::string& file) {
    u64 title_id{};
    const auto v_file = Core::GetGameFileFromPath(QtCommon::vfs, file);
    const auto loader = Loader::GetLoader(*QtCommon::system, v_file);

    if (loader == nullptr || loader->ReadProgramId(title_id) != Loader::ResultStatus::Success) {
        QMessageBox::information(this, tr("Properties"),
                                 tr("The game properties could not be loaded."));
        return;
    }

    OpenPerGameConfiguration(title_id, file);
}

void MainWindow::OnLinkToRyujinx(const u64& program_id) {
    namespace fs = std::filesystem;

    fs::path ryu_dir;

    // find an existing Ryujinx linked path in config.ini; if it exists, use it as a "hint"
    // If it's not defined in config.ini, use default
    const fs::path existing_path =
        UISettings::values.ryujinx_link_paths
            .value(program_id, QDir(Common::FS::GetLegacyPath(Common::FS::RyujinxDir)))
            .filesystemAbsolutePath();

    // this function also prompts the user to manually specify a portable location
    ryu_dir = QtCommon::FS::GetRyujinxSavePath(existing_path, program_id);

    if (ryu_dir.empty())
        return;

    const std::string user_id = GetProfileIDString();
    if (user_id.empty())
        return;

    const std::string hex_program = fmt::format("{:016X}", program_id);

    const fs::path eden_dir = FrontendCommon::DataManager::GetDataDir(
                                  FrontendCommon::DataManager::DataDir::Saves, user_id) /
                              hex_program;

    // CheckUnlink basically just checks to see if one or both are linked, and prompts the user to
    // unlink if this is the case.
    // If it returns false, neither dir is linked so it's fine to continue
    if (!QtCommon::FS::CheckUnlink(eden_dir, ryu_dir)) {
        RyujinxDialog dialog(eden_dir, ryu_dir, this);
        if (dialog.exec() == QDialog::Accepted) {
            UISettings::values.ryujinx_link_paths.insert(
                program_id,
                QString::fromStdString(Common::FS::GetRyuPathFromSavePath(ryu_dir).string()));
        }
    } else {
        UISettings::values.ryujinx_link_paths.remove(program_id);
    }

    config->SaveAllValues();
}

void MainWindow::OnMenuLoadFile() {
    if (is_load_file_select_active) {
        return;
    }

    is_load_file_select_active = true;
    const QString extensions =
        QStringLiteral("*.")
            .append(QtCommon::supported_file_extensions.join(QStringLiteral(" *.")))
            .append(QStringLiteral(" main"));
    const QString file_filter = tr("Switch Executable (%1);;All Files (*.*)",
                                   "%1 is an identifier for the Switch executable file extensions.")
                                    .arg(extensions);
    const QString filename = QFileDialog::getOpenFileName(
        this, tr("Load File"), QString::fromStdString(UISettings::values.roms_path), file_filter);
    is_load_file_select_active = false;

    if (filename.isEmpty()) {
        return;
    }

    UISettings::values.roms_path = QFileInfo(filename).path().toStdString();
    BootGame(filename, ApplicationAppletParameters());
}

void MainWindow::OnMenuLoadFolder() {
    const QString dir_path =
        QFileDialog::getExistingDirectory(this, tr("Open Extracted ROM Directory"));

    if (dir_path.isNull()) {
        return;
    }

    const QDir dir{dir_path};
    const QStringList matching_main = dir.entryList({QStringLiteral("main")}, QDir::Files);
    if (matching_main.size() == 1) {
        BootGame(dir.path() + QDir::separator() + matching_main[0], ApplicationAppletParameters());
    } else {
        QMessageBox::warning(this, tr("Invalid Directory Selected"),
                             tr("The directory you have selected does not contain a 'main' file."));
    }
}

void MainWindow::IncrementInstallProgress() {
    if (install_progress) {
        install_progress->setValue(install_progress->value() + 1);
    }
}

void MainWindow::OnMenuInstallToNAND() {
    if (emulation_running || m_nand_install_session) {
        return;
    }
    const QString file_filter =
        tr("Installable Switch File (*.nca *.nsp *.nsz *.xci *.xcz);;Nintendo Content Archive "
           "(*.nca);;Nintendo Submission Package (*.nsp *.nsz);;NX Cartridge "
           "Image (*.xci *.xcz)");

    QStringList filenames = QFileDialog::getOpenFileNames(
        this, tr("Install Files"), QString::fromStdString(UISettings::values.roms_path),
        file_filter);

    if (filenames.isEmpty()) {
        return;
    }

    InstallFilesToNAND(filenames);
}

void MainWindow::InstallFilesToNAND(const QStringList& filenames) {
    if (filenames.isEmpty() || m_nand_install_session || m_is_closing_window) {
        return;
    }

    InstallDialog installDialog(this, filenames);
    if (installDialog.exec() == QDialog::Rejected) {
        return;
    }

    if (m_nand_install_session || m_is_closing_window) {
        return;
    }

    const QStringList files = installDialog.GetFiles();

    if (files.isEmpty()) {
        return;
    }

    // Save folder location of the first selected file
    UISettings::values.roms_path = QFileInfo(filenames[0]).path().toStdString();

    // This would only overflow above 2^51 bytes (2.252 PB)
    int total_size = 0;
    for (const QString& file : files) {
        total_size += static_cast<int>(QFile(file).size() / CopyBufferSize);
    }
    if (total_size < 0) {
        LOG_CRITICAL(Frontend, "Attempting to install too many files, aborting.");
        return;
    }

    m_nand_install_session = std::make_unique<NandInstallSession>();
    m_nand_install_session->files = files;

    ui->action_Install_File_NAND->setEnabled(false);

    install_progress = new QProgressDialog(QString{}, tr("Cancel"), 0, total_size, this);
    install_progress->setWindowFlags(windowFlags() & ~Qt::WindowMaximizeButtonHint);
    install_progress->setAutoClose(false);
    install_progress->setAutoReset(false);
    install_progress->setFixedWidth(installDialog.GetMinimumWidth() + 40);

    const auto canceled_flag = m_nand_install_session->canceled;
    QPointer<QProgressDialog> progress_ptr = install_progress;
    connect(install_progress, &QProgressDialog::canceled, this, [canceled_flag, progress_ptr]() {
        canceled_flag->store(true, std::memory_order_release);
        if (progress_ptr) {
            progress_ptr->setLabelText(tr("Cancelling installation..."));
            progress_ptr->setCancelButton(nullptr);
        }
    });
    install_progress->show();

    if (!m_nand_install_watcher) {
        m_nand_install_watcher = new QFutureWatcher<ContentManager::InstallResult>(this);
        connect(m_nand_install_watcher, &QFutureWatcher<ContentManager::InstallResult>::finished,
                this, [this]() {
                    if (!m_nand_install_session) {
                        return;
                    }
                    const QString finished_file =
                        m_nand_install_session->files.value(m_nand_install_session->current_index);
                    const auto result = m_nand_install_watcher->result();
                    RecordNANDInstallResult(finished_file, result);
                    ++m_nand_install_session->current_index;
                    StartNextNANDInstallFile();
                });
    }

    StartNextNANDInstallFile();
}

void MainWindow::StartNextNANDInstallFile() {
    if (!m_nand_install_session) {
        return;
    }

    if (m_is_closing_window ||
        m_nand_install_session->canceled->load(std::memory_order_acquire) ||
        m_nand_install_session->current_index >= m_nand_install_session->files.size()) {
        FinishNANDInstallSession();
        return;
    }

    const QString file = m_nand_install_session->files[m_nand_install_session->current_index];
    const int remaining = static_cast<int>(m_nand_install_session->files.size() -
                                           m_nand_install_session->current_index);

    if (install_progress) {
        install_progress->setWindowTitle(tr("%n file(s) remaining", "", remaining));
        install_progress->setLabelText(
            tr("Installing file \"%1\"...").arg(QFileInfo(file).fileName()));
    }

    if (file.endsWith(QStringLiteral("nsp"), Qt::CaseInsensitive) ||
        file.endsWith(QStringLiteral("nsz"), Qt::CaseInsensitive) ||
        file.endsWith(QStringLiteral("xci"), Qt::CaseInsensitive) ||
        file.endsWith(QStringLiteral("xcz"), Qt::CaseInsensitive)) {
        const auto canceled_flag = m_nand_install_session->canceled;
        const auto progress_callback = [this, canceled_flag](size_t size, size_t progress) {
            (void)size;
            (void)progress;
            if (canceled_flag->load(std::memory_order_acquire)) {
                return true;
            }
            emit UpdateInstallProgress();
            return canceled_flag->load(std::memory_order_acquire);
        };
        const std::string file_std = file.toStdString();
        m_nand_install_future = QtConcurrent::run([file_std, progress_callback]() {
            return ContentManager::InstallNSP(*QtCommon::system, *QtCommon::vfs, file_std,
                                              progress_callback);
        });
        m_nand_install_watcher->setFuture(m_nand_install_future);
    } else {
        const auto result = InstallNCA(file);
        if (!m_nand_install_session) {
            return;
        }
        RecordNANDInstallResult(file, result);
        ++m_nand_install_session->current_index;
        QTimer::singleShot(0, this, &MainWindow::StartNextNANDInstallFile);
    }
}

void MainWindow::RecordNANDInstallResult(const QString& file,
                                         ContentManager::InstallResult result) {
    if (!m_nand_install_session) {
        return;
    }

    switch (result) {
    case ContentManager::InstallResult::Success:
        m_nand_install_session->new_files.append(QFileInfo(file).fileName());
        break;
    case ContentManager::InstallResult::Overwrite:
        m_nand_install_session->overwritten_files.append(QFileInfo(file).fileName());
        break;
    case ContentManager::InstallResult::Failure:
        m_nand_install_session->failed_files.append(QFileInfo(file).fileName());
        break;
    case ContentManager::InstallResult::BaseInstallAttempted:
        m_nand_install_session->failed_files.append(QFileInfo(file).fileName());
        m_nand_install_session->detected_base_install = true;
        break;
    }
}

void MainWindow::FinishNANDInstallSession() {
    if (!m_nand_install_session) {
        return;
    }

    auto session = std::move(m_nand_install_session);

    if (install_progress) {
        install_progress->disconnect(this);
        install_progress->close();
        install_progress->deleteLater();
        install_progress = nullptr;
    }

    if (m_is_closing_window) {
        return;
    }

    if (session->detected_base_install) {
        QMessageBox::warning(
            this, tr("Install Results"),
            tr("To avoid possible conflicts, we discourage users from installing base games to the "
               "NAND.\nPlease, only use this feature to install updates and DLC."));
    }

    const QString install_results =
        (session->new_files.isEmpty()
             ? QString{}
             : tr("%n file(s) were newly installed\n", "", session->new_files.size())) +
        (session->overwritten_files.isEmpty()
             ? QString{}
             : tr("%n file(s) were overwritten\n", "", session->overwritten_files.size())) +
        (session->failed_files.isEmpty()
             ? QString{}
             : tr("%n file(s) failed to install\n", "", session->failed_files.size()));

    if (!install_results.isEmpty()) {
        QMessageBox::information(this, tr("Install Results"), install_results);
    }

    if (!session->new_files.isEmpty() || !session->overwritten_files.isEmpty()) {
        game_list->CancelPopulate();
        GameCoverLoader::Instance().Clear();
        QtCommon::Game::ResetMetadata(false);
        game_list->SchedulePopulateAsync();
    }
    ui->action_Install_File_NAND->setEnabled(true);
}

void MainWindow::CancelAndWaitNANDInstall() {
    if (m_nand_install_session && m_nand_install_session->canceled) {
        m_nand_install_session->canceled->store(true, std::memory_order_release);
    }
    if (m_nand_install_watcher) {
        m_nand_install_watcher->disconnect(this);
    }
    if (m_nand_install_future.isRunning()) {
        m_nand_install_future.waitForFinished();
    }
    if (install_progress) {
        install_progress->disconnect(this);
        install_progress->close();
        install_progress->deleteLater();
        install_progress = nullptr;
    }
    m_nand_install_session.reset();
}

ContentManager::InstallResult MainWindow::InstallNCA(const QString& filename) {
    const QStringList tt_options{tr("System Application"),
                                 tr("System Archive"),
                                 tr("System Application Update"),
                                 tr("Firmware Package (Type A)"),
                                 tr("Firmware Package (Type B)"),
                                 tr("Game"),
                                 tr("Game Update"),
                                 tr("Game DLC"),
                                 tr("Delta Title")};
    bool ok;
    const auto item = QInputDialog::getItem(
        this, tr("Select NCA Install Type..."),
        tr("Please select the type of title you would like to install this NCA as:\n(In "
           "most instances, the default 'Game' is fine.)"),
        tt_options, 5, false, &ok);

    auto index = tt_options.indexOf(item);
    if (!ok || index == -1) {
        QMessageBox::warning(this, tr("Failed to Install"),
                             tr("The title type you selected for the NCA is invalid."));
        return ContentManager::InstallResult::Failure;
    }

    // If index is equal to or past Game, add the jump in TitleType.
    if (index >= 5) {
        index += static_cast<size_t>(FileSys::TitleType::Application) -
                 static_cast<size_t>(FileSys::TitleType::FirmwarePackageB);
    }

    const bool is_application = index >= static_cast<s32>(FileSys::TitleType::Application);
    const auto& fs_controller = QtCommon::system->GetFileSystemController();
    auto* registered_cache = is_application ? fs_controller.GetUserNANDContents()
                                            : fs_controller.GetSystemNANDContents();

    const auto canceled_flag =
        m_nand_install_session ? m_nand_install_session->canceled : nullptr;
    const auto progress_callback = [this, canceled_flag](size_t size, size_t progress) {
        (void)size;
        (void)progress;
        emit UpdateInstallProgress();
        if (canceled_flag && canceled_flag->load(std::memory_order_acquire)) {
            return true;
        }
        if (install_progress && install_progress->wasCanceled()) {
            return true;
        }
        return false;
    };
    return ContentManager::InstallNCA(*QtCommon::vfs, filename.toStdString(), *registered_cache,
                                      static_cast<FileSys::TitleType>(index), progress_callback);
}

void MainWindow::OnMenuRecentFile() {
    QAction* action = qobject_cast<QAction*>(sender());
    assert(action);

    const QString filename = action->data().toString();
    if (QFileInfo::exists(filename)) {
        BootGame(filename, ApplicationAppletParameters());
    } else {
        // Display an error message and remove the file from the list.
        QMessageBox::information(this, tr("File not found"),
                                 tr("File \"%1\" not found").arg(filename));

        UISettings::values.recent_files.removeOne(filename);
        UpdateRecentFiles();
    }
}

void MainWindow::OnStartGame() {
    PreventOSSleep();

    QtCommon::emu_thread->SetRunning(true);

    UpdateMenuState();
    OnTasStateChanged();

    const u64 started_prog_id = QtCommon::system->GetApplicationProcessProgramID();
    play_time_manager->SetProgramId(started_prog_id);
    play_time_manager->Start();
    if (started_prog_id != 0) {
        QThreadPool::globalInstance()->start([started_prog_id] {
            StormSaveSyncDialog::CreateAutoBackupForTitle(started_prog_id);
        });
    }

    discord_rpc->Update();
    Common::FeralGamemode::Start();

    const bool enable_floating = UISettings::values.enable_floating_translate_button.GetValue();
    if (enable_floating) {
        QWidget* target_parent = render_window ? static_cast<QWidget*>(render_window) : static_cast<QWidget*>(this);
        if (!floating_translate_button) {
            floating_translate_button = new FloatingTranslateButton(target_parent);
            connect(floating_translate_button, &FloatingTranslateButton::TranslateRequested, this, &MainWindow::OnTranslateScreen);
            connect(floating_translate_button, &FloatingTranslateButton::OpenSettingsRequested, this, &MainWindow::OnOpenTranslatorSettings);
            connect(floating_translate_button, &FloatingTranslateButton::ToggleHUDRequested, this, [this]() {
                if (m_game_translator) {
                    m_game_translator->ToggleHUD();
                }
            });
        } else if (render_window && floating_translate_button->parent() != render_window) {
            floating_translate_button->setParent(render_window);
        }
        if (render_window) {
            floating_translate_button->move(std::max(10, render_window->width() - 76), std::max(10, render_window->height() - 110));
        }
        floating_translate_button->SetVisibleState(true);
    } else if (floating_translate_button) {
        floating_translate_button->SetVisibleState(false);
    }
}

void MainWindow::OnRestartGame() {
    if (!QtCommon::system->IsPoweredOn()) {
        return;
    }

    if (ConfirmShutdownGame()) {
        // Make a copy since ShutdownGame edits game_path
        const auto current_game = QString(current_game_path);
        ShutdownGame();
        BootGame(current_game, ApplicationAppletParameters());
    }
}

void MainWindow::OnPauseGame() {
    QtCommon::emu_thread->SetRunning(false);
    play_time_manager->Stop();
    UpdateMenuState();
    AllowOSSleep();
    Common::FeralGamemode::Stop();
}

void MainWindow::OnPauseContinueGame() {
    if (emulation_running) {
        if (QtCommon::emu_thread->IsRunning()) {
            OnPauseGame();
        } else {
            OnStartGame();
        }
    }
}

void MainWindow::OnStopGame() {
    if (m_is_stopping_emulation || !emulation_running) {
        return;
    }
    disconnect(render_window, &GRenderWindow::Closed, this, &MainWindow::OnStopGame);
    if (ConfirmShutdownGame()) {
        m_is_stopping_emulation = true;
        play_time_manager->Stop();
        if (OnShutdownBegin()) {
            OnShutdownBeginDialog();
        } else {
            OnEmulationStopped();
        }
    } else {
        connect(render_window, &GRenderWindow::Closed, this, &MainWindow::OnStopGame);
    }
}

bool MainWindow::ConfirmShutdownGame() {
    if (UISettings::values.confirm_before_stopping.GetValue() == ConfirmStop::Ask_Always) {
        if (QtCommon::system->GetExitLocked()) {
            if (!ConfirmForceLockedExit()) {
                return false;
            }
        } else {
            if (!ConfirmChangeGame()) {
                return false;
            }
        }
    } else {
        if (UISettings::values.confirm_before_stopping.GetValue() ==
                ConfirmStop::Ask_Based_On_Game &&
            QtCommon::system->GetExitLocked()) {
            if (!ConfirmForceLockedExit()) {
                return false;
            }
        }
    }
    return true;
}

void MainWindow::OnLoadComplete() {
    loading_screen->OnLoadComplete();
    if (emulation_running) {
        render_window->show();
        render_window->setFocus();
    }

    if (!perf_overlay) {
        perf_overlay = new PerformanceOverlay(this);
        perf_overlay->setVisible(ui->action_Show_Performance_Overlay->isChecked());

        connect(perf_overlay, &PerformanceOverlay::closed, perf_overlay,
                [this]() { ui->action_Show_Performance_Overlay->setChecked(false); });
    }
}

void MainWindow::OnExecuteProgram(std::size_t program_index) {
    ShutdownGame();

    auto params = ApplicationAppletParameters();
    if (program_index >= 0x0100000000000000ULL) {
        params.program_id = program_index;
        params.program_index = 0;
    } else {
        params.program_index = static_cast<s32>(program_index);
        params.program_id = 0;
    }
    params.launch_type = Service::AM::LaunchType::ApplicationInitiated;
    BootGame(last_filename_booted, params);
}

void MainWindow::OnExit() {
    if (m_tray_icon) {
        m_tray_icon->hide();
    }
    ShutdownGame();
    close();
}

void MainWindow::OnSaveConfig() {
    QtCommon::system->ApplySettings();
    config->SaveAllValues();
}

void MainWindow::ErrorDisplayDisplayError(QString error_code, QString error_text) {
    error_applet = new OverlayDialog(render_window, *QtCommon::system, error_code, error_text,
                                     QString{}, tr("OK"), Qt::AlignLeft | Qt::AlignVCenter);
    SCOPE_EXIT {
        error_applet->deleteLater();
        error_applet = nullptr;
    };
    error_applet->exec();
    if (!QtCommon::system || QtCommon::system->IsShuttingDown() || m_is_closing_window) {
        return;
    }
    emit ErrorDisplayFinished();
}

void MainWindow::ErrorDisplayRequestExit() {
    if (error_applet) {
        error_applet->reject();
    }
}

void MainWindow::OnMenuReportCompatibility() {
    QtCommon::Frontend::Critical(
        tr("Function Disabled"),
        tr("Compatibility list reporting is currently disabled. Check back later!"));
}

void MainWindow::OpenURL(const QUrl& url) {
    const bool open = QDesktopServices::openUrl(url);
    if (!open) {
        QMessageBox::warning(this, tr("Error opening URL"),
                             tr("Unable to open the URL \"%1\".").arg(url.toString()));
    }
}

void MainWindow::OnOpenModsPage() {
    OpenURL(QUrl(QStringLiteral("https://stormgamesworld.ru")));
}

void MainWindow::OnOpenQuickstartGuide() {
    OpenURL(QUrl(QStringLiteral("https://github.com/ReiKatari/STORM_SWITCH#readme")));
}

void MainWindow::OnOpenFAQ() {
    OpenURL(QUrl(QStringLiteral("https://github.com/ReiKatari/STORM_SWITCH#faq")));
}

void MainWindow::ToggleFullscreen() {
    const bool want_fs = ui->action_Fullscreen->isChecked();
    UISettings::values.fullscreen.SetValue(want_fs);
    if (!emulation_running) {
        if (want_fs) {
            showFullScreen();
        } else {
            showNormal();
        }
        return;
    }
    if (want_fs) {
        ShowFullscreen();
    } else {
        HideFullscreen();
    }
}
