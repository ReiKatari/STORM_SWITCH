// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2018 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <array>
#include <cinttypes>
#include <cstring>
#include <iterator>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "common/assert.h"
#include "common/common_types.h"
#include "common/hex_util.h"
#include "common/logging.h"
#include "common/settings.h"
#include "common/string_util.h"
#include "core/core.h"
#include "core/file_sys/common_funcs.h"
#include "core/file_sys/content_archive.h"
#include "core/file_sys/errors.h"
#include "core/file_sys/fs_directory.h"
#include "core/file_sys/fs_filesystem.h"
#include "core/file_sys/nca_metadata.h"
#include "core/file_sys/patch_manager.h"
#include "core/file_sys/romfs.h"
#include "core/file_sys/romfs_factory.h"
#include "core/file_sys/savedata_factory.h"
#include "core/file_sys/system_archive/system_archive.h"
#include "core/file_sys/vfs/vfs.h"
#include "core/hle/result.h"
#include "core/hle/service/cmif_serialization.h"
#include "core/hle/service/filesystem/filesystem.h"
#include "core/hle/service/filesystem/fsp/fs_i_filesystem.h"
#include "core/hle/service/filesystem/fsp/fs_i_multi_commit_manager.h"
#include "core/hle/service/filesystem/fsp/fs_i_save_data_info_reader.h"
#include "core/hle/service/filesystem/fsp/fs_i_storage.h"
#include "core/hle/service/filesystem/fsp/fsp_srv.h"
#include "core/hle/service/filesystem/fsp/save_data_transfer_prohibiter.h"
#include "core/hle/service/filesystem/romfs_controller.h"
#include "core/hle/service/filesystem/save_data_controller.h"
#include "core/hle/service/hle_ipc.h"
#include "core/hle/service/ipc_helpers.h"
#include "core/loader/loader.h"
#include "core/reporter.h"

namespace Service::FileSystem {

namespace {

Result GetStorageIdForSaveSpace(FileSys::SaveDataSpaceId space_id, FileSys::StorageId& out_id) {
    switch (space_id) {
    case FileSys::SaveDataSpaceId::User:
    case FileSys::SaveDataSpaceId::Temporary:
        out_id = FileSys::StorageId::NandUser;
        return ResultSuccess;
    case FileSys::SaveDataSpaceId::SdSystem:
    case FileSys::SaveDataSpaceId::SdUser:
        out_id = FileSys::StorageId::SdCard;
        return ResultSuccess;
    case FileSys::SaveDataSpaceId::System:
    case FileSys::SaveDataSpaceId::ProperSystem:
    case FileSys::SaveDataSpaceId::SafeMode:
        out_id = FileSys::StorageId::NandSystem;
        return ResultSuccess;
    default:
        LOG_WARNING(Service_FS, "Unrecognized SaveDataSpaceId: {:02X}", static_cast<u8>(space_id));
        return FileSys::ResultTargetNotFound;
    }
}

bool MatchesSaveDataFilter(const FileSys::SaveDataFilter& filter,
                           const FileSys::SaveDataAttribute& attr) {
    if (filter.use_program_id && attr.program_id != filter.attribute.program_id) {
        return false;
    }
    if (filter.use_save_data_type && attr.type != filter.attribute.type) {
        return false;
    }
    if (filter.use_user_id && attr.user_id != filter.attribute.user_id) {
        return false;
    }
    if (filter.use_save_data_id &&
        attr.system_save_data_id != filter.attribute.system_save_data_id) {
        return false;
    }
    if (filter.use_index && attr.index != filter.attribute.index) {
        return false;
    }
    if (static_cast<u8>(filter.rank) <= static_cast<u8>(FileSys::SaveDataRank::Secondary) &&
        attr.rank != filter.rank) {
        return false;
    }
    return true;
}

void PersistInitialExtraDataIfAbsent(const FileSys::VirtualDir& save_dir,
                                     FileSys::ProgramId process_program_id,
                                     const FileSys::SaveDataAttribute& attr, u64 owner_id,
                                     s64 size, s64 journal_size, u32 flags) {
    if (save_dir == nullptr ||
        FileSys::SaveDataFactory::ReadExtraDataFromDir(save_dir).has_value()) {
        return;
    }
    FileSys::SaveDataAttribute resolved = attr;
    if ((resolved.type == FileSys::SaveDataType::Account ||
         resolved.type == FileSys::SaveDataType::Device) &&
        resolved.program_id == 0) {
        resolved.program_id = process_program_id;
    }
    const auto extra = FileSys::SaveDataFactory::MakeDefaultExtraData(
        save_dir, resolved, owner_id, size, journal_size, flags);
    FileSys::SaveDataFactory::WriteExtraDataToDir(save_dir, extra);
}

} // namespace

FSP_SRV::FSP_SRV(Core::System& system_)
    : ServiceFramework{system_, "fsp-srv"}, fsc{system.GetFileSystemController()},
      content_provider{system.GetContentProvider()}, reporter{system.GetReporter()} {
    // clang-format off
    static const FunctionInfo functions[] = {
        {0, nullptr, "OpenFileSystem"},
        {1, D<&FSP_SRV::SetCurrentProcess>, "SetCurrentProcess"},
        {2, D<&FSP_SRV::OpenDataFileSystemByCurrentProcess>, "OpenDataFileSystemByCurrentProcess"},
        {7, D<&FSP_SRV::OpenFileSystemWithPatch>, "OpenFileSystemWithPatch"},
        {8, nullptr, "OpenFileSystemWithId"},
        {9, nullptr, "OpenDataFileSystemByApplicationId"},
        {11, nullptr, "OpenBisFileSystem"},
        {12, nullptr, "OpenBisStorage"},
        {13, nullptr, "InvalidateBisCache"},
        {17, nullptr, "OpenHostFileSystem"},
        {18, D<&FSP_SRV::OpenSdCardFileSystem>, "OpenSdCardFileSystem"},
        {19, nullptr, "FormatSdCardFileSystem"},
        {21, nullptr, "DeleteSaveDataFileSystem"},
        {22, D<&FSP_SRV::CreateSaveDataFileSystem>, "CreateSaveDataFileSystem"},
        {23, D<&FSP_SRV::CreateSaveDataFileSystemBySystemSaveDataId>, "CreateSaveDataFileSystemBySystemSaveDataId"},
        {24, nullptr, "RegisterSaveDataFileSystemAtomicDeletion"},
        {25, nullptr, "DeleteSaveDataFileSystemBySaveDataSpaceId"},
        {26, nullptr, "FormatSdCardDryRun"},
        {27, D<&FSP_SRV::IsExFatSupported>, "IsExFatSupported"},
        {28, nullptr, "DeleteSaveDataFileSystemBySaveDataAttribute"},
        {30, nullptr, "OpenGameCardStorage"},
        {31, nullptr, "OpenGameCardFileSystem"},
        {32, D<&FSP_SRV::ExtendSaveDataFileSystem>, "ExtendSaveDataFileSystem"},
        {33, nullptr, "DeleteCacheStorage"},
        {34, D<&FSP_SRV::GetCacheStorageSize>, "GetCacheStorageSize"},
        {35, nullptr, "CreateSaveDataFileSystemByHashSalt"},
        {36, nullptr, "OpenHostFileSystemWithOption"},
        {37, D<&FSP_SRV::CreateSaveDataFileSystemWithCreationInfo2>, "CreateSaveDataFileSystemWithCreationInfo2"},
        {51, D<&FSP_SRV::OpenSaveDataFileSystem>, "OpenSaveDataFileSystem"},
        {52, D<&FSP_SRV::OpenSaveDataFileSystemBySystemSaveDataId>, "OpenSaveDataFileSystemBySystemSaveDataId"},
        {53, D<&FSP_SRV::OpenReadOnlySaveDataFileSystem>, "OpenReadOnlySaveDataFileSystem"},
        {57, D<&FSP_SRV::ReadSaveDataFileSystemExtraDataBySaveDataSpaceId>, "ReadSaveDataFileSystemExtraDataBySaveDataSpaceId"},
        {58, D<&FSP_SRV::ReadSaveDataFileSystemExtraData>, "ReadSaveDataFileSystemExtraData"},
        {59, D<&FSP_SRV::WriteSaveDataFileSystemExtraData>, "WriteSaveDataFileSystemExtraData"},
        {60, nullptr, "OpenSaveDataInfoReader"},
        {61, D<&FSP_SRV::OpenSaveDataInfoReaderBySaveDataSpaceId>, "OpenSaveDataInfoReaderBySaveDataSpaceId"},
        {62, D<&FSP_SRV::OpenSaveDataInfoReaderOnlyCacheStorage>, "OpenSaveDataInfoReaderOnlyCacheStorage"},
        {64, nullptr, "OpenSaveDataInternalStorageFileSystem"},
        {65, nullptr, "UpdateSaveDataMacForDebug"},
        {66, nullptr, "WriteSaveDataFileSystemExtraData2"},
        {67, D<&FSP_SRV::FindSaveDataWithFilter>, "FindSaveDataWithFilter"},
        {68, D<&FSP_SRV::OpenSaveDataInfoReaderBySaveDataFilter>, "OpenSaveDataInfoReaderBySaveDataFilter"},
        {69, D<&FSP_SRV::ReadSaveDataFileSystemExtraDataBySaveDataAttribute>, "ReadSaveDataFileSystemExtraDataBySaveDataAttribute"},
        {70, D<&FSP_SRV::WriteSaveDataFileSystemExtraDataWithMaskBySaveDataAttribute>, "WriteSaveDataFileSystemExtraDataWithMaskBySaveDataAttribute"},
        {71, D<&FSP_SRV::ReadSaveDataFileSystemExtraDataWithMaskBySaveDataAttribute>, "ReadSaveDataFileSystemExtraDataWithMaskBySaveDataAttribute"},
        {80, nullptr, "OpenSaveDataMetaFile"},
        {81, nullptr, "OpenSaveDataTransferManager"},
        {82, nullptr, "OpenSaveDataTransferManagerVersion2"},
        {83, D<&FSP_SRV::OpenSaveDataTransferProhibiter>, "OpenSaveDataTransferProhibiter"},
        {84, nullptr, "ListApplicationAccessibleSaveDataOwnerId"},
        {85, nullptr, "OpenSaveDataTransferManagerForSaveDataRepair"},
        {86, nullptr, "OpenSaveDataMover"},
        {87, nullptr, "OpenSaveDataTransferManagerForRepair"},
        {100, nullptr, "OpenImageDirectoryFileSystem"},
        {101, nullptr, "OpenBaseFileSystem"},
        {102, nullptr, "FormatBaseFileSystem"},
        {110, D<&FSP_SRV::OpenContentStorageFileSystem>, "OpenContentStorageFileSystem"},
        {120, nullptr, "OpenCloudBackupWorkStorageFileSystem"},
        {130, nullptr, "OpenCustomStorageFileSystem"},
        {200, D<&FSP_SRV::OpenDataStorageByCurrentProcess>, "OpenDataStorageByCurrentProcess"},
        {201, D<&FSP_SRV::OpenDataStorageByProgramId>, "OpenDataStorageByProgramId"},
        {202, D<&FSP_SRV::OpenDataStorageByDataId>, "OpenDataStorageByDataId"},
        {203, D<&FSP_SRV::OpenPatchDataStorageByCurrentProcess>, "OpenPatchDataStorageByCurrentProcess"},
        {204, D<&FSP_SRV::OpenDataFileSystemByProgramIndex>, "OpenDataFileSystemByProgramIndex"},
        {205, D<&FSP_SRV::OpenDataStorageWithProgramIndex>, "OpenDataStorageWithProgramIndex"},
        {206, &FSP_SRV::OpenDataStorageByPath, "OpenDataStorageByPath"},
        {210, D<&FSP_SRV::SetCurrentProcess>, "SetCurrentProcess"},
        {211, D<&FSP_SRV::OpenDataStorageByProgramIdForBatchRead>, "OpenDataStorageByProgramIdForBatchRead"}, // [23.0.0+]
        {212, D<&FSP_SRV::OpenDataStorageWithProgramIndexForBatchRead>, "OpenDataStorageWithProgramIndexForBatchRead"}, // [23.0.0+]
        {213, &FSP_SRV::OpenDataStorageByPathForBatchRead, "OpenDataStorageByPathForBatchRead"}, // [23.0.0+]
        {400, nullptr, "OpenDeviceOperator"},
        {500, nullptr, "OpenSdCardDetectionEventNotifier"},
        {501, nullptr, "OpenGameCardDetectionEventNotifier"},
        {510, nullptr, "OpenSystemDataUpdateEventNotifier"},
        {511, nullptr, "NotifySystemDataUpdateEvent"},
        {520, nullptr, "SimulateGameCardDetectionEvent"},
        {600, nullptr, "SetCurrentPosixTime"},
        {601, nullptr, "QuerySaveDataTotalSize"},
        {602, nullptr, "VerifySaveDataFileSystem"},
        {603, nullptr, "CorruptSaveDataFileSystem"},
        {604, nullptr, "CreatePaddingFile"},
        {605, nullptr, "DeleteAllPaddingFiles"},
        {606, nullptr, "GetRightsId"},
        {607, nullptr, "RegisterExternalKey"},
        {608, nullptr, "UnregisterAllExternalKey"},
        {609, nullptr, "GetRightsIdByPath"},
        {610, nullptr, "GetRightsIdAndKeyGenerationByPath"},
        {611, nullptr, "SetCurrentPosixTimeWithTimeDifference"},
        {612, nullptr, "GetFreeSpaceSizeForSaveData"},
        {613, nullptr, "VerifySaveDataFileSystemBySaveDataSpaceId"},
        {614, nullptr, "CorruptSaveDataFileSystemBySaveDataSpaceId"},
        {615, nullptr, "QuerySaveDataInternalStorageTotalSize"},
        {616, nullptr, "GetSaveDataCommitId"},
        {617, nullptr, "UnregisterExternalKey"},
        {620, nullptr, "SetSdCardEncryptionSeed"},
        {630, nullptr, "SetSdCardAccessibility"},
        {631, D<&FSP_SRV::IsSdCardAccessible>, "IsSdCardAccessible"},
        {640, nullptr, "IsSignedSystemPartitionOnSdCardValid"},
        {700, nullptr, "OpenAccessFailureResolver"},
        {701, nullptr, "GetAccessFailureDetectionEvent"},
        {702, nullptr, "IsAccessFailureDetected"},
        {710, nullptr, "ResolveAccessFailure"},
        {720, nullptr, "AbandonAccessFailure"},
        {800, nullptr, "GetAndClearFileSystemProxyErrorInfo"},
        {810, nullptr, "RegisterProgramIndexMapInfo"},
        {1000, nullptr, "SetBisRootForHost"},
        {1001, nullptr, "SetSaveDataSize"},
        {1002, nullptr, "SetSaveDataRootPath"},
        {1003, D<&FSP_SRV::DisableAutoSaveDataCreation>, "DisableAutoSaveDataCreation"},
        {1004, D<&FSP_SRV::SetGlobalAccessLogMode>, "SetGlobalAccessLogMode"},
        {1005, D<&FSP_SRV::GetGlobalAccessLogMode>, "GetGlobalAccessLogMode"},
        {1006, D<&FSP_SRV::OutputAccessLogToSdCard>, "OutputAccessLogToSdCard"},
        {1007, nullptr, "RegisterUpdatePartition"},
        {1008, nullptr, "OpenRegisteredUpdatePartition"},
        {1009, nullptr, "GetAndClearMemoryReportInfo"},
        {1010, nullptr, "SetDataStorageRedirectTarget"},
        {1011, D<&FSP_SRV::GetProgramIndexForAccessLog>, "GetProgramIndexForAccessLog"},
        {1012, nullptr, "GetFsStackUsage"},
        {1013, nullptr, "UnsetSaveDataRootPath"},
        {1014, nullptr, "OutputMultiProgramTagAccessLog"},
        {1016, D<&FSP_SRV::FlushAccessLogOnSdCard>, "FlushAccessLogOnSdCard"},
        {1017, nullptr, "OutputApplicationInfoAccessLog"},
        {1018, nullptr, "SetDebugOption"},
        {1019, nullptr, "UnsetDebugOption"},
        {1100, nullptr, "OverrideSaveDataTransferTokenSignVerificationKey"},
        {1110, nullptr, "CorruptSaveDataFileSystemBySaveDataSpaceId2"},
        {1200, D<&FSP_SRV::OpenMultiCommitManager>, "OpenMultiCommitManager"},
        {1300, nullptr, "OpenBisWiper"},
    };
    // clang-format on
    RegisterHandlers(functions);

    if (Settings::values.enable_fs_access_log) {
        access_log_mode = AccessLogMode::SdCard;
    }
}

FSP_SRV::~FSP_SRV() = default;

Result FSP_SRV::SetCurrentProcess(ClientProcessId pid) {
    current_process_id = *pid;

    LOG_DEBUG(Service_FS, "called. current_process_id={:#016x}", current_process_id);

    R_RETURN(
        fsc.OpenProcess(&program_id, &save_data_controller, &romfs_controller, current_process_id));
}

Result FSP_SRV::OpenFileSystemWithPatch(OutInterface<IFileSystem> out_interface,
                                        FileSystemProxyType type, u64 open_program_id) {
    LOG_ERROR(Service_FS, "(STUBBED) called with type={}, program_id={:016X}", type,
              open_program_id);

    if (type != FileSystemProxyType::Manual) {
        LOG_WARNING(Service_FS, "Unsupported FileSystemProxyType={}", type);
        R_THROW(FileSys::ResultInvalidArgument);
    }
    const auto manual_romfs = romfs_controller->OpenPatchedRomFS(
        open_program_id, FileSys::ContentRecordType::HtmlDocument);

    if (!manual_romfs) {
        LOG_WARNING(Service_FS, "Patched RomFS not found for program_id={:016X}", open_program_id);
        R_THROW(FileSys::ResultTargetNotFound);
    }

    const auto extracted_romfs = FileSys::ExtractRomFS(manual_romfs);
    if (!extracted_romfs) {
        LOG_WARNING(Service_FS, "Failed to extract RomFS for program_id={:016X}", open_program_id);
        R_THROW(FileSys::ResultTargetNotFound);
    }

    *out_interface = std::make_shared<IFileSystem>(
        system, extracted_romfs, SizeGetter::FromStorageId(fsc, FileSys::StorageId::NandUser));

    R_SUCCEED();
}

Result FSP_SRV::OpenSdCardFileSystem(OutInterface<IFileSystem> out_interface) {
    LOG_DEBUG(Service_FS, "called");

    FileSys::VirtualDir sdmc_dir{};
    fsc.OpenSDMC(&sdmc_dir);

    *out_interface = std::make_shared<IFileSystem>(
        system, sdmc_dir, SizeGetter::FromStorageId(fsc, FileSys::StorageId::SdCard));

    R_SUCCEED();
}

Result FSP_SRV::CreateSaveDataFileSystem(FileSys::SaveDataCreationInfo save_create_struct,
                                         FileSys::SaveDataAttribute save_struct, u128 uid) {
    LOG_DEBUG(Service_FS, "called save_struct = {}, uid = {:016X}{:016X}", save_struct.DebugInfo(),
              uid[1], uid[0]);

    FileSys::VirtualDir save_data_dir{};
    R_TRY(save_data_controller->CreateSaveData(&save_data_dir, FileSys::SaveDataSpaceId::User,
                                               save_struct));
    PersistInitialExtraDataIfAbsent(save_data_dir, program_id, save_struct,
                                    save_create_struct.owner_id, save_create_struct.size,
                                    save_create_struct.journal_size, save_create_struct.flags);
    R_SUCCEED();
}

Result FSP_SRV::CreateSaveDataFileSystemBySystemSaveDataId(
    FileSys::SaveDataAttribute save_struct, FileSys::SaveDataCreationInfo save_create_struct) {
    LOG_DEBUG(Service_FS, "called save_struct = {}", save_struct.DebugInfo());

    FileSys::VirtualDir save_data_dir{};
    R_TRY(save_data_controller->CreateSaveData(&save_data_dir, FileSys::SaveDataSpaceId::System,
                                               save_struct));
    PersistInitialExtraDataIfAbsent(save_data_dir, program_id, save_struct,
                                    save_create_struct.owner_id, save_create_struct.size,
                                    save_create_struct.journal_size, save_create_struct.flags);
    R_SUCCEED();
}

Result FSP_SRV::CreateSaveDataFileSystemWithCreationInfo2(
    FileSys::SaveDataCreationInfo2 save_data_creation_info) {
    FileSys::VirtualDir save_data_dir{};
    R_TRY(save_data_controller->CreateSaveData(&save_data_dir, save_data_creation_info.space_id,
                                               save_data_creation_info.attribute));
    PersistInitialExtraDataIfAbsent(
        save_data_dir, program_id, save_data_creation_info.attribute,
        save_data_creation_info.owner_id, save_data_creation_info.size,
        save_data_creation_info.journal_size, save_data_creation_info.flags);
    R_SUCCEED();
}

Result FSP_SRV::IsExFatSupported(Out<bool> out_is_supported) {
    LOG_WARNING(Service_FS, "(STUBBED) called");

    *out_is_supported = true;

    R_SUCCEED();
}

Result FSP_SRV::OpenSaveDataFileSystem(OutInterface<IFileSystem> out_interface,
                                       FileSys::SaveDataSpaceId space_id,
                                       FileSys::SaveDataAttribute attribute) {
    LOG_INFO(Service_FS, "called.");

    FileSys::StorageId id{};
    R_TRY(GetStorageIdForSaveSpace(space_id, id));

    FileSys::VirtualDir dir{};
    R_TRY(save_data_controller->OpenSaveData(&dir, space_id, attribute));

    *out_interface =
        std::make_shared<IFileSystem>(system, std::move(dir), SizeGetter::FromStorageId(fsc, id));

    R_SUCCEED();
}

Result FSP_SRV::OpenSaveDataFileSystemBySystemSaveDataId(OutInterface<IFileSystem> out_interface,
                                                         FileSys::SaveDataSpaceId space_id,
                                                         FileSys::SaveDataAttribute attribute) {
    LOG_INFO(Service_FS, "called, space_id={}, {}",
             space_id, attribute.DebugInfo());

    R_UNLESS(attribute.system_save_data_id != FileSys::InvalidSystemSaveDataId,
             FileSys::ResultInvalidArgument);

    FileSys::StorageId id{};
    R_TRY(GetStorageIdForSaveSpace(space_id, id));

    if (attribute.program_id == 0) {
        attribute.program_id = program_id;
    }

    FileSys::VirtualDir dir{};
    R_TRY(save_data_controller->OpenSaveData(&dir, space_id, attribute));

    *out_interface =
        std::make_shared<IFileSystem>(system, std::move(dir), SizeGetter::FromStorageId(fsc, id));

    R_SUCCEED();
}

Result FSP_SRV::OpenReadOnlySaveDataFileSystem(OutInterface<IFileSystem> out_interface,
                                               FileSys::SaveDataSpaceId space_id,
                                               FileSys::SaveDataAttribute attribute) {
    LOG_WARNING(Service_FS, "(STUBBED) called, delegating to 51 OpenSaveDataFilesystem");
    R_RETURN(OpenSaveDataFileSystem(out_interface, space_id, attribute));
}

Result FSP_SRV::OpenSaveDataInfoReaderBySaveDataSpaceId(
    OutInterface<ISaveDataInfoReader> out_interface, FileSys::SaveDataSpaceId space) {
    LOG_INFO(Service_FS, "called, space={}", space);

    *out_interface = std::make_shared<ISaveDataInfoReader>(system, save_data_controller, space);

    R_SUCCEED();
}

Result FSP_SRV::OpenSaveDataInfoReaderOnlyCacheStorage(
    OutInterface<ISaveDataInfoReader> out_interface) {
    LOG_WARNING(Service_FS, "(STUBBED) called");

    *out_interface = std::make_shared<ISaveDataInfoReader>(system, save_data_controller,
                                                           FileSys::SaveDataSpaceId::Temporary);

    R_SUCCEED();
}

Result FSP_SRV::OpenSaveDataInfoReaderBySaveDataFilter(
    OutInterface<ISaveDataInfoReader> out_interface, FileSys::SaveDataSpaceId space_id,
    FileSys::SaveDataFilter filter) {
    LOG_DEBUG(Service_FS, "called, space_id={}, use_program_id={}, program_id={:016X}", space_id,
              filter.use_program_id, filter.attribute.program_id);
    *out_interface = std::make_shared<ISaveDataInfoReader>(system, save_data_controller, space_id);
    R_SUCCEED();
}

Result FSP_SRV::OpenContentStorageFileSystem(OutInterface<IFileSystem> out_interface,
                                             ContentStorageId content_storage_id) {
    LOG_DEBUG(Service_FS, "called, content_storage_id={}", static_cast<u32>(content_storage_id));
    FileSys::StorageId storage_id = FileSys::StorageId::None;
    switch (content_storage_id) {
    case ContentStorageId::System:
        storage_id = FileSys::StorageId::NandSystem;
        break;
    case ContentStorageId::User:
        storage_id = FileSys::StorageId::NandUser;
        break;
    case ContentStorageId::SdCard:
        storage_id = FileSys::StorageId::SdCard;
        break;
    default:
        R_RETURN(FileSys::ResultInvalidArgument);
    }
    auto dir = fsc.GetContentDirectory(content_storage_id);
    R_UNLESS(dir != nullptr, FileSys::ResultTargetNotFound);
    *out_interface =
        std::make_shared<IFileSystem>(system, std::move(dir), SizeGetter::FromStorageId(fsc, storage_id));
    R_SUCCEED();
}

Result FSP_SRV::OpenDataFileSystemByProgramIndex(OutInterface<IFileSystem> out_interface,
                                                 u8 program_index) {
    LOG_DEBUG(Service_FS, "called, program_index={}", program_index);
    auto patched_romfs = romfs_controller->OpenPatchedRomFSWithProgramIndex(
        program_id, program_index, FileSys::ContentRecordType::Program);
    R_UNLESS(patched_romfs != nullptr, FileSys::ResultTargetNotFound);
    auto extracted_romfs = FileSys::ExtractRomFS(patched_romfs);
    R_UNLESS(extracted_romfs != nullptr, FileSys::ResultTargetNotFound);
    *out_interface = std::make_shared<IFileSystem>(
        system, std::move(extracted_romfs),
        SizeGetter::FromStorageId(fsc, FileSys::StorageId::NandUser));
    R_SUCCEED();
}

Result FSP_SRV::ResolveSaveDataDirectory(FileSys::VirtualDir& out_dir,
                                         FileSys::SaveDataAttribute& out_attr,
                                         FileSys::SaveDataSpaceId space_id,
                                         const FileSys::SaveDataAttribute& attribute) const {
    R_UNLESS(save_data_controller != nullptr, FileSys::ResultTargetNotFound);

    FileSys::VirtualDir space_dir{};
    R_TRY(save_data_controller->OpenSaveDataSpace(&space_dir, space_id));
    R_UNLESS(space_dir != nullptr, FileSys::ResultTargetNotFound);

    out_attr = attribute;
    if ((out_attr.type == FileSys::SaveDataType::Account ||
         out_attr.type == FileSys::SaveDataType::Device) &&
        out_attr.program_id == 0) {
        out_attr.program_id = program_id;
    }

    const std::string rel_path = FileSys::SaveDataFactory::GetSpaceRelativePath(
        program_id, space_dir, space_id, out_attr.type, out_attr.program_id, out_attr.user_id,
        out_attr.system_save_data_id);
    if (!rel_path.empty()) {
        out_dir = space_dir->GetDirectoryRelative(rel_path);
    }

    if (out_dir == nullptr && (out_attr.type == FileSys::SaveDataType::Account ||
                               out_attr.type == FileSys::SaveDataType::Device)) {
        const u64 base_tid = FileSys::GetBaseTitleID(out_attr.program_id);
        if (base_tid != 0 && base_tid != out_attr.program_id) {
            const std::string base_rel = FileSys::SaveDataFactory::GetSpaceRelativePath(
                base_tid, space_dir, space_id, out_attr.type, base_tid, out_attr.user_id,
                out_attr.system_save_data_id);
            if (!base_rel.empty()) {
                out_dir = space_dir->GetDirectoryRelative(base_rel);
                if (out_dir != nullptr) {
                    out_attr.program_id = base_tid;
                }
            }
        }
    }

    R_UNLESS(out_dir != nullptr, FileSys::ResultTargetNotFound);
    R_SUCCEED();
}

Result FSP_SRV::FindSaveEntryById(FileSys::SaveDataFactory::SaveDataEntry& out_entry,
                                  FileSys::SaveDataSpaceId space_id, u64 save_data_id) const {
    R_UNLESS(save_data_controller != nullptr, FileSys::ResultTargetNotFound);

    FileSys::VirtualDir space_dir{};
    R_TRY(save_data_controller->OpenSaveDataSpace(&space_dir, space_id));
    const auto entries = FileSys::SaveDataFactory::EnumerateSaveData(space_id, space_dir);

    for (const auto& entry : entries) {
        if (entry.save_data_id == save_data_id) {
            out_entry = entry;
            R_SUCCEED();
        }
    }

    if (save_data_id != 0) {
        for (const auto& entry : entries) {
            if (entry.attribute.system_save_data_id == save_data_id ||
                entry.attribute.program_id == save_data_id) {
                out_entry = entry;
                R_SUCCEED();
            }
        }
    }

    R_THROW(FileSys::ResultTargetNotFound);
}

Result FSP_SRV::ReadExtraDataForDir(OutBuffer<BufferAttr_HipcMapAlias>& out_buffer,
                                    const FileSys::VirtualDir& save_dir,
                                    const FileSys::SaveDataAttribute& attr,
                                    std::span<const u8> mask) const {
    R_UNLESS(save_dir != nullptr, FileSys::ResultTargetNotFound);
    if (out_buffer.empty()) {
        R_SUCCEED();
    }
    R_UNLESS(out_buffer.data() != nullptr, FileSys::ResultNullptrArgument);

    const auto persisted = FileSys::SaveDataFactory::ReadExtraDataFromDir(save_dir);
    const auto extra = persisted.value_or(
        FileSys::SaveDataFactory::MakeDefaultExtraData(save_dir, attr));

    std::array<u8, sizeof(FileSys::SaveDataExtraData)> src_bytes{};
    std::memcpy(src_bytes.data(), &extra, sizeof(extra));

    std::memset(out_buffer.data(), 0, out_buffer.size());
    const std::size_t copy_len = (std::min)(out_buffer.size(), src_bytes.size());
    if (mask.empty()) {
        std::memcpy(out_buffer.data(), src_bytes.data(), copy_len);
    } else {
        const std::size_t masked_len = (std::min)(copy_len, mask.size());
        for (std::size_t i = 0; i < masked_len; ++i) {
            out_buffer[i] = static_cast<u8>(src_bytes[i] & mask[i]);
        }
    }

    R_SUCCEED();
}

Result FSP_SRV::WriteExtraDataForDir(const FileSys::VirtualDir& save_dir,
                                     const FileSys::SaveDataAttribute& attr,
                                     std::span<const u8> in_bytes,
                                     std::span<const u8> mask) const {
    R_UNLESS(save_dir != nullptr, FileSys::ResultTargetNotFound);

    auto extra = FileSys::SaveDataFactory::ReadExtraDataFromDir(save_dir).value_or(
        FileSys::SaveDataFactory::MakeDefaultExtraData(save_dir, attr));

    std::array<u8, sizeof(FileSys::SaveDataExtraData)> dst_bytes{};
    std::memcpy(dst_bytes.data(), &extra, sizeof(extra));

    if (mask.empty()) {
        const std::size_t copy_len = (std::min)(dst_bytes.size(), in_bytes.size());
        if (copy_len > 0 && in_bytes.data() != nullptr) {
            std::memcpy(dst_bytes.data(), in_bytes.data(), copy_len);
        }
    } else {
        const std::size_t masked_len =
            (std::min)({dst_bytes.size(), in_bytes.size(), mask.size()});
        if (masked_len > 0 && in_bytes.data() != nullptr && mask.data() != nullptr) {
            for (std::size_t i = 0; i < masked_len; ++i) {
                dst_bytes[i] =
                    static_cast<u8>((dst_bytes[i] & ~mask[i]) | (in_bytes[i] & mask[i]));
            }
        }
    }

    std::memcpy(&extra, dst_bytes.data(), sizeof(extra));
    if (!FileSys::SaveDataFactory::WriteExtraDataToDir(save_dir, extra)) {
        R_THROW(FileSys::ResultPermissionDenied);
    }

    R_SUCCEED();
}

Result FSP_SRV::FindSaveDataWithFilter(Out<s64> out_count,
                                       OutBuffer<BufferAttr_HipcMapAlias> out_buffer,
                                       FileSys::SaveDataSpaceId space_id,
                                       FileSys::SaveDataFilter filter) {
    LOG_DEBUG(Service_FS, "called, space_id={}, filter.attr={}", space_id,
              filter.attribute.DebugInfo());

    *out_count = 0;
    R_UNLESS(save_data_controller != nullptr, FileSys::ResultTargetNotFound);

    FileSys::VirtualDir space_dir{};
    R_TRY(save_data_controller->OpenSaveDataSpace(&space_dir, space_id));
    R_UNLESS(space_dir != nullptr, FileSys::ResultTargetNotFound);

    const auto entries = FileSys::SaveDataFactory::EnumerateSaveData(space_id, space_dir);
    const std::size_t max_entries =
        out_buffer.size() / sizeof(ISaveDataInfoReader::SaveDataInfo);

    std::vector<ISaveDataInfoReader::SaveDataInfo> matched;
    matched.reserve(entries.size());
    for (const auto& entry : entries) {
        if (!MatchesSaveDataFilter(filter, entry.attribute)) {
            continue;
        }
        ISaveDataInfoReader::SaveDataInfo info{};
        info.save_id_unknown = entry.save_data_id;
        info.space = entry.space;
        info.type = entry.attribute.type;
        std::memcpy(info.user_id.data(), entry.attribute.user_id.data(), sizeof(info.user_id));
        info.save_id = entry.attribute.system_save_data_id;
        info.title_id = entry.attribute.program_id;
        info.save_image_size = entry.save_image_size;
        info.index = entry.attribute.index;
        info.rank = entry.attribute.rank;
        matched.push_back(info);
    }

    const std::size_t write_count = (std::min)(max_entries, matched.size());
    if (write_count > 0 && out_buffer.data() != nullptr) {
        std::memcpy(out_buffer.data(), matched.data(),
                    write_count * sizeof(ISaveDataInfoReader::SaveDataInfo));
    }
    *out_count = static_cast<s64>(write_count);

    R_SUCCEED();
}

Result FSP_SRV::WriteSaveDataFileSystemExtraData(InBuffer<BufferAttr_HipcMapAlias> buffer,
                                                 FileSys::SaveDataSpaceId space_id,
                                                 u64 save_data_id) {
    LOG_DEBUG(Service_FS, "called, space_id={}, save_data_id={:016X}", space_id, save_data_id);

    FileSys::SaveDataFactory::SaveDataEntry entry{};
    R_TRY(FindSaveEntryById(entry, space_id, save_data_id));
    R_RETURN(WriteExtraDataForDir(entry.dir, entry.attribute, buffer));
}

Result FSP_SRV::WriteSaveDataFileSystemExtraDataWithMaskBySaveDataAttribute(
    InBuffer<BufferAttr_HipcMapAlias> buffer, InBuffer<BufferAttr_HipcMapAlias> mask_buffer,
    FileSys::SaveDataSpaceId space_id, FileSys::SaveDataAttribute attribute) {
    LOG_DEBUG(Service_FS, "called, space_id={}, {}", space_id, attribute.DebugInfo());

    FileSys::VirtualDir save_dir{};
    FileSys::SaveDataAttribute resolved_attr{};
    R_TRY(ResolveSaveDataDirectory(save_dir, resolved_attr, space_id, attribute));
    R_RETURN(WriteExtraDataForDir(save_dir, resolved_attr, buffer, mask_buffer));
}

Result FSP_SRV::ReadSaveDataFileSystemExtraDataWithMaskBySaveDataAttribute(
    FileSys::SaveDataSpaceId space_id, FileSys::SaveDataAttribute attribute,
    InBuffer<BufferAttr_HipcMapAlias> mask_buffer, OutBuffer<BufferAttr_HipcMapAlias> out_buffer) {
    LOG_DEBUG(Service_FS, "called, space_id={}, {}", space_id, attribute.DebugInfo());

    FileSys::VirtualDir save_dir{};
    FileSys::SaveDataAttribute resolved_attr{};
    R_TRY(ResolveSaveDataDirectory(save_dir, resolved_attr, space_id, attribute));
    R_RETURN(ReadExtraDataForDir(out_buffer, save_dir, resolved_attr, mask_buffer));
}

Result FSP_SRV::ReadSaveDataFileSystemExtraData(OutBuffer<BufferAttr_HipcMapAlias> out_buffer,
                                                u64 save_data_id) {
    LOG_DEBUG(Service_FS, "called, save_data_id={:016X}", save_data_id);

    static constexpr std::array<FileSys::SaveDataSpaceId, 7> SearchSpaces = {
        FileSys::SaveDataSpaceId::User,         FileSys::SaveDataSpaceId::System,
        FileSys::SaveDataSpaceId::SdUser,       FileSys::SaveDataSpaceId::SdSystem,
        FileSys::SaveDataSpaceId::Temporary,    FileSys::SaveDataSpaceId::ProperSystem,
        FileSys::SaveDataSpaceId::SafeMode,
    };

    for (const auto space : SearchSpaces) {
        FileSys::SaveDataFactory::SaveDataEntry entry{};
        if (FindSaveEntryById(entry, space, save_data_id).IsSuccess()) {
            R_RETURN(ReadExtraDataForDir(out_buffer, entry.dir, entry.attribute));
        }
    }

    R_THROW(FileSys::ResultTargetNotFound);
}

Result FSP_SRV::ReadSaveDataFileSystemExtraDataBySaveDataAttribute(
    OutBuffer<BufferAttr_HipcMapAlias> out_buffer, FileSys::SaveDataSpaceId space_id,
    FileSys::SaveDataAttribute attribute) {
    LOG_DEBUG(Service_FS, "called, space_id={}, {}", space_id, attribute.DebugInfo());

    FileSys::VirtualDir save_dir{};
    FileSys::SaveDataAttribute resolved_attr{};
    R_TRY(ResolveSaveDataDirectory(save_dir, resolved_attr, space_id, attribute));
    R_RETURN(ReadExtraDataForDir(out_buffer, save_dir, resolved_attr));
}

Result FSP_SRV::ReadSaveDataFileSystemExtraDataBySaveDataSpaceId(
    OutBuffer<BufferAttr_HipcMapAlias> out_buffer, FileSys::SaveDataSpaceId space_id,
    u64 save_data_id) {
    LOG_DEBUG(Service_FS, "called, space_id={}, save_data_id={:016X}", space_id, save_data_id);

    FileSys::SaveDataFactory::SaveDataEntry entry{};
    R_TRY(FindSaveEntryById(entry, space_id, save_data_id));
    R_RETURN(ReadExtraDataForDir(out_buffer, entry.dir, entry.attribute));
}

Result FSP_SRV::OpenSaveDataTransferProhibiter(
    OutInterface<ISaveDataTransferProhibiter> out_prohibiter, u64 id) {
    LOG_WARNING(Service_FS, "(STUBBED) called, id={:016X}", id);
    *out_prohibiter = std::make_shared<ISaveDataTransferProhibiter>(system);
    R_SUCCEED();
}

Result FSP_SRV::OpenDataFileSystemByCurrentProcess(OutInterface<IFileSystem> out_interface) {
    LOG_DEBUG(Service_FS, "called");

    if (!romfs) {
        auto current_romfs = romfs_controller->OpenRomFSCurrentProcess();
        if (!current_romfs) {
            LOG_CRITICAL(Service_FS, "No file system interface available!");
            R_RETURN(FileSys::ResultTargetNotFound);
        }

        romfs = current_romfs;
    }

    auto extracted_romfs = FileSys::ExtractRomFS(romfs);
    if (!extracted_romfs) {
        LOG_CRITICAL(Service_FS, "Failed to extract RomFS for the current process!");
        R_RETURN(FileSys::ResultTargetNotFound);
    }

    *out_interface = std::make_shared<IFileSystem>(
        system, extracted_romfs, SizeGetter::FromStorageId(fsc, FileSys::StorageId::NandUser));

    R_SUCCEED();
}

Result FSP_SRV::OpenDataStorageByCurrentProcess(OutInterface<IStorage> out_interface) {
    LOG_DEBUG(Service_FS, "called");

    if (!romfs) {
        auto current_romfs = romfs_controller->OpenRomFSCurrentProcess();
        if (!current_romfs) {
            // TODO (bunnei): Find the right error code to use here
            LOG_CRITICAL(Service_FS, "No file system interface available!");
            R_RETURN(FileSys::ResultTargetNotFound);
        }

        romfs = current_romfs;
    }

    *out_interface = std::make_shared<IStorage>(system, romfs);

    R_SUCCEED();
}

Result FSP_SRV::OpenDataStorageByProgramId(OutInterface<IStorage> out_interface,
                                           FileSys::StorageId storage_id, u64 title_id) {
    LOG_INFO(Service_FS, "OpenDataStorageByProgramId: called with storage_id={:02X}, title_id={:016X}",
             static_cast<u8>(storage_id), title_id);
    return OpenDataStorageByDataId(out_interface, storage_id, 0, title_id);
}

Result FSP_SRV::OpenDataStorageByDataId(OutInterface<IStorage> out_interface,
                                        FileSys::StorageId storage_id, u32 unknown, u64 title_id) {
    LOG_INFO(Service_FS, "OpenDataStorageByDataId: called with storage_id={:02X}, unknown={:08X}, title_id={:016X}",
             static_cast<u8>(storage_id), unknown, title_id);

    std::array<u64, 4> candidates{title_id, 0, 0, 0};
    size_t candidate_count = 1;
    if ((title_id & 0xFF00000000000000ULL) == 0x0400000000000000ULL ||
        (title_id & 0xFF00000000000000ULL) == 0x0100000000000000ULL) {
        const u64 alt_prefix = (title_id & 0xFF00000000000000ULL) == 0x0400000000000000ULL
                                   ? 0x0100000000000000ULL
                                   : 0x0400000000000000ULL;
        const u64 alt_tid = (title_id & 0x00FFFFFFFFFFFFFFULL) | alt_prefix;
        candidates[candidate_count++] = title_id ^ 0x1000ULL;
        candidates[candidate_count++] = alt_tid;
        candidates[candidate_count++] = alt_tid ^ 0x1000ULL;
    }

    auto record_type = FileSys::ContentRecordType::Data;
    u64 resolved_title_id = title_id;
    FileSys::VirtualFile data{};
    for (const auto cand_type :
         {FileSys::ContentRecordType::Data, FileSys::ContentRecordType::Program}) {
        for (size_t i = 0; i < candidate_count; ++i) {
            const u64 cand_tid = candidates[i];
            data = romfs_controller->OpenRomFS(cand_tid, storage_id, cand_type);
            if (data) {
                record_type = cand_type;
                resolved_title_id = cand_tid;
                break;
            }
        }
        if (data) {
            break;
        }
    }
    if (data && resolved_title_id != title_id) {
        LOG_INFO(Service_FS, "OpenDataStorageByDataId: resolved {:016X} -> {:016X} (type={})",
                 title_id, resolved_title_id,
                 record_type == FileSys::ContentRecordType::Data ? "Data" : "Program");
    }

    if (!data) {
        const auto archive = FileSys::SystemArchive::SynthesizeSystemArchive(title_id);

        if (archive != nullptr) {
            *out_interface = std::make_shared<IStorage>(system, archive);
            R_SUCCEED();
        }

        LOG_WARNING(Service_FS,
                    "Data storage for title_id={:016X}, storage_id={:02X} not found (empty or missing RomFS). Returning ResultTargetNotFound.",
                    title_id, static_cast<u8>(storage_id));
        R_RETURN(FileSys::ResultTargetNotFound);
    }

    const FileSys::PatchManager pm{resolved_title_id, fsc, content_provider};

    auto base =
        romfs_controller->OpenBaseNca(resolved_title_id, storage_id, record_type);
    auto patched = pm.PatchRomFS(base.get(), std::move(data), record_type);
    if (!patched) {
        LOG_WARNING(Service_FS, "PatchRomFS returned nullptr for data storage title_id={:016X}", title_id);
        R_RETURN(FileSys::ResultTargetNotFound);
    }

    LOG_INFO(Service_FS, "OpenDataStorageByDataId: Successfully mounted Data RomFS for title_id={:016X}, size={}",
             title_id, patched->GetSize());
    auto storage = std::make_shared<IStorage>(system, std::move(patched));

    *out_interface = std::move(storage);
    R_SUCCEED();
}

Result FSP_SRV::OpenPatchDataStorageByCurrentProcess(OutInterface<IStorage> out_interface,
                                                     FileSys::StorageId storage_id, u64 title_id) {
    LOG_INFO(Service_FS, "OpenPatchDataStorageByCurrentProcess: called with storage_id={:02X}, title_id={:016X}",
             static_cast<u8>(storage_id), title_id);

    const auto target_title_id = title_id != 0 ? title_id : program_id;
    auto data = romfs_controller->OpenPatchedRomFS(target_title_id, FileSys::ContentRecordType::Program);
    if (!data) {
        data = romfs_controller->OpenPatchedRomFS(target_title_id, FileSys::ContentRecordType::Data);
    }
    if (!data) {
        data = romfs_controller->OpenRomFS(target_title_id, storage_id, FileSys::ContentRecordType::Data);
    }

    if (!data) {
        LOG_WARNING(Service_FS, "Patch data storage for title_id={:016X}, storage_id={:02X} not found.",
                    target_title_id, static_cast<u8>(storage_id));
        R_RETURN(FileSys::ResultTargetNotFound);
    }

    *out_interface = std::make_shared<IStorage>(system, std::move(data));
    R_SUCCEED();
}

Result FSP_SRV::OpenDataStorageWithProgramIndex(OutInterface<IStorage> out_interface,
                                                u8 program_index) {
    LOG_DEBUG(Service_FS, "called, program_index={}", program_index);

    auto patched_romfs = romfs_controller->OpenPatchedRomFSWithProgramIndex(
        program_id, program_index, FileSys::ContentRecordType::Program);

    if (!patched_romfs) {
        // TODO: Find the right error code to use here
        LOG_ERROR(Service_FS, "Could not open storage with program_index={}", program_index);
        R_RETURN(FileSys::ResultTargetNotFound);
    }

    *out_interface = std::make_shared<IStorage>(system, std::move(patched_romfs));

    R_SUCCEED();
}

Result FSP_SRV::OpenDataStorageByProgramIdForBatchRead(OutInterface<IStorage> out_interface,
                                                       u64 target_program_id) {
    LOG_DEBUG(Service_FS, "called (HOS 23.0.0+ ProgramId={:016X})", target_program_id);
    auto patched_romfs = romfs_controller->OpenPatchedRomFS(
        target_program_id, FileSys::ContentRecordType::Program);
    if (!patched_romfs) {
        return OpenDataStorageByCurrentProcess(out_interface);
    }
    *out_interface = std::make_shared<IStorage>(system, std::move(patched_romfs));
    R_SUCCEED();
}

Result FSP_SRV::OpenDataStorageWithProgramIndexForBatchRead(OutInterface<IStorage> out_interface,
                                                            u8 program_index) {
    LOG_DEBUG(Service_FS, "called (HOS 23.0.0+ program_index={})", program_index);
    return OpenDataStorageWithProgramIndex(out_interface, program_index);
}

void FSP_SRV::OpenDataStorageByPath(HLERequestContext& ctx) {
    const Result res = OpenDataStorageByPathImpl(ctx, false);
    if (res.IsError()) {
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(res);
    }
}

void FSP_SRV::OpenDataStorageByPathForBatchRead(HLERequestContext& ctx) {
    const Result res = OpenDataStorageByPathImpl(ctx, true);
    if (res.IsError()) {
        IPC::ResponseBuilder rb{ctx, 2};
        rb.Push(res);
    }
}

Result FSP_SRV::OpenDataStorageByPathImpl(HLERequestContext& ctx, bool for_batch_read) {
    std::string path;
    if (ctx.CanReadBuffer(0)) {
        const auto buf = ctx.ReadBuffer(0);
        path = Common::StringFromFixedZeroTerminatedBuffer(
            reinterpret_cast<const char*>(buf.data()), buf.size());
    }

    IPC::RequestParser rp{ctx};
    u32 raw_type = 0;
    u64 raw_tid = 0;
    if (ctx.GetDataPayloadOffset() != 0) {
        raw_type = rp.Pop<u32>();
        raw_tid = rp.Pop<u64>();
    }

    LOG_DEBUG(Service_FS, "OpenDataStorageByPath{}: path='{}', type={}, tid={:016X}",
              for_batch_read ? "ForBatchRead" : "", path, raw_type, raw_tid);

    FileSys::VirtualFile target_file = nullptr;

    auto try_open_dir_file = [&](const FileSys::VirtualDir& dir, std::string_view rel) {
        if (!dir || rel.empty()) {
            return;
        }
        while (!rel.empty() && (rel.front() == '/' || rel.front() == '\\')) {
            rel.remove_prefix(1);
        }
        if (!rel.empty()) {
            target_file = dir->GetFileRelative(rel);
        }
    };

    if (path.starts_with("@Sdcard:") || path.starts_with("@sdcard:")) {
        FileSys::VirtualDir sdmc{};
        if (fsc.OpenSDMC(&sdmc).IsSuccess()) {
            try_open_dir_file(sdmc, std::string_view(path).substr(8));
        }
    } else if (path.starts_with("@User:") || path.starts_with("@user:")) {
        try_open_dir_file(fsc.GetUserNANDContentDirectory(), std::string_view(path).substr(6));
    } else if (path.starts_with("@System:") || path.starts_with("@system:")) {
        try_open_dir_file(fsc.GetSystemNANDContentDirectory(), std::string_view(path).substr(8));
    } else if (path.starts_with("@Registered:") || path.starts_with("@registered:")) {
        try_open_dir_file(fsc.GetSDMCContentDirectory(), std::string_view(path).substr(12));
    }

    if (!target_file) {
        u64 resolved_tid = raw_tid;
        if (resolved_tid == 0) {
            for (size_t pos = 0; pos + 16 <= path.size(); ++pos) {
                bool is_hex = true;
                for (size_t k = 0; k < 16; ++k) {
                    const char ch = path[pos + k];
                    const bool ok = (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f') ||
                                    (ch >= 'A' && ch <= 'F');
                    if (!ok) {
                        is_hex = false;
                        break;
                    }
                }
                if (is_hex) {
                    resolved_tid = std::strtoull(path.substr(pos, 16).c_str(), nullptr, 16);
                    break;
                }
            }
        }
        if (resolved_tid != 0 && romfs_controller != nullptr) {
            target_file =
                romfs_controller->OpenPatchedRomFS(resolved_tid, FileSys::ContentRecordType::Data);
            if (!target_file) {
                target_file = romfs_controller->OpenPatchedRomFS(
                    resolved_tid, FileSys::ContentRecordType::Program);
            }
        }
    }

    if (!target_file &&
        (path.empty() || path.starts_with("rom:") || path.starts_with("@Rom:") ||
         path.starts_with("@Code:"))) {
        if (romfs_controller != nullptr) {
            target_file = romfs_controller->OpenRomFSCurrentProcess();
        }
    }

    if (!target_file) {
        LOG_WARNING(Service_FS, "OpenDataStorageByPath{}: target not found for path='{}'",
                    for_batch_read ? "ForBatchRead" : "", path);
        R_RETURN(FileSys::ResultTargetNotFound);
    }

    IPC::ResponseBuilder rb{ctx, 2, 0, 1};
    rb.Push(ResultSuccess);
    rb.PushIpcInterface<IStorage>(ctx, system, std::move(target_file));
    R_SUCCEED();
}

Result FSP_SRV::IsSdCardAccessible(Out<bool> out_is_accessible) {
    LOG_DEBUG(Service_FS, "(STUBBED) called");

    *out_is_accessible = true;

    R_SUCCEED();
}

Result FSP_SRV::DisableAutoSaveDataCreation() {
    LOG_DEBUG(Service_FS, "called");

    save_data_controller->SetAutoCreate(false);

    R_SUCCEED();
}

Result FSP_SRV::SetGlobalAccessLogMode(AccessLogMode access_log_mode_) {
    LOG_DEBUG(Service_FS, "called, access_log_mode={}", access_log_mode_);

    access_log_mode = access_log_mode_;

    R_SUCCEED();
}

Result FSP_SRV::GetGlobalAccessLogMode(Out<AccessLogMode> out_access_log_mode) {
    LOG_DEBUG(Service_FS, "called");

    *out_access_log_mode = access_log_mode;

    R_SUCCEED();
}

Result FSP_SRV::OutputAccessLogToSdCard(InBuffer<BufferAttr_HipcMapAlias> log_message_buffer) {
    LOG_DEBUG(Service_FS, "called");

    auto log = Common::StringFromFixedZeroTerminatedBuffer(
        reinterpret_cast<const char*>(log_message_buffer.data()), log_message_buffer.size());
    reporter.SaveFSAccessLog(log);

    R_SUCCEED();
}

Result FSP_SRV::GetProgramIndexForAccessLog(Out<AccessLogVersion> out_access_log_version,
                                            Out<u32> out_access_log_program_index) {
    LOG_DEBUG(Service_FS, "(STUBBED) called");

    *out_access_log_version = AccessLogVersion::Latest;
    *out_access_log_program_index = access_log_program_index;

    R_SUCCEED();
}

Result FSP_SRV::FlushAccessLogOnSdCard() {
    LOG_DEBUG(Service_FS, "(STUBBED) called");

    R_SUCCEED();
}

Result FSP_SRV::ExtendSaveDataFileSystem(FileSys::SaveDataSpaceId space_id, u64 save_data_id,
                                         s64 available_size, s64 journal_size) {
    // We don't have an index of save data ids, so we can't implement this.
    LOG_WARNING(Service_FS,
                "(STUBBED) called, space_id={}, save_data_id={:016X}, available_size={:#x}, "
                "journal_size={:#x}",
                space_id, save_data_id, available_size, journal_size);
    R_SUCCEED();
}

Result FSP_SRV::GetCacheStorageSize(s32 index, Out<s64> out_data_size, Out<s64> out_journal_size) {
    LOG_WARNING(Service_FS, "(STUBBED) called with index={}", index);

    *out_data_size = 0;
    *out_journal_size = 0;

    R_SUCCEED();
}

Result FSP_SRV::OpenMultiCommitManager(OutInterface<IMultiCommitManager> out_interface) {
    LOG_DEBUG(Service_FS, "called");

    *out_interface = std::make_shared<IMultiCommitManager>(system);

    R_SUCCEED();
}

} // namespace Service::FileSystem
