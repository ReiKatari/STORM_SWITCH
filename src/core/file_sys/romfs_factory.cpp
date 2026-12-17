// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2018 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <memory>
#include "common/assert.h"
#include "common/common_types.h"
#include "common/logging.h"
#include "core/file_sys/common_funcs.h"
#include "core/file_sys/content_archive.h"
#include "core/file_sys/nca_metadata.h"
#include "core/file_sys/patch_manager.h"
#include "core/file_sys/registered_cache.h"
#include "core/file_sys/romfs_factory.h"
#include "core/hle/kernel/k_process.h"
#include "core/hle/service/filesystem/filesystem.h"
#include "core/loader/loader.h"

namespace FileSys {

RomFSFactory::RomFSFactory(Loader::AppLoader& app_loader, ContentProvider& provider,
                           Service::FileSystem::FileSystemController& controller)
    : content_provider{provider}, filesystem_controller{controller} {
    base_nca = app_loader.GetNCA();

    // Load the RomFS from the app
    if (app_loader.ReadRomFS(file) != Loader::ResultStatus::Success) {
        if (base_nca != nullptr && base_nca->GetRomFS() != nullptr) {
            file = base_nca->GetRomFS();
        } else {
            LOG_WARNING(Service_FS, "Unable to read base RomFS");
        }
    }

    updatable = app_loader.IsRomFSUpdatable();
}

RomFSFactory::~RomFSFactory() = default;

void RomFSFactory::SetPackedUpdate(VirtualFile update_raw_file) {
    packed_update_raw = std::move(update_raw_file);
}

VirtualFile RomFSFactory::OpenCurrentProcess(u64 current_process_title_id) const {
    VirtualFile effective_file = file;
    if (effective_file == nullptr && base_nca != nullptr) {
        effective_file = base_nca->GetRomFS();
    }

    if (!updatable) {
        return effective_file;
    }

    const auto type = ContentRecordType::Program;
    const auto nca = content_provider.GetEntry(current_process_title_id, type);
    const NCA* nca_ptr = nca != nullptr ? nca.get() : base_nca.get();

    const PatchManager patch_manager{current_process_title_id, filesystem_controller,
                                     content_provider};
    return patch_manager.PatchRomFS(nca_ptr, effective_file, ContentRecordType::Program, packed_update_raw);
}

VirtualFile RomFSFactory::OpenPatchedRomFS(u64 title_id, ContentRecordType type) const {
    auto nca = content_provider.GetEntry(title_id, type);

    if (nca == nullptr) {
        return nullptr;
    }

    const PatchManager patch_manager{title_id, filesystem_controller, content_provider};

    return patch_manager.PatchRomFS(nca.get(), nca->GetRomFS(), type);
}

VirtualFile RomFSFactory::OpenPatchedRomFSWithProgramIndex(u64 title_id, u8 program_index,
                                                           ContentRecordType type) const {
    const auto res_title_id = GetBaseTitleIDWithProgramIndex(title_id, program_index);
    if (auto romfs = OpenPatchedRomFS(res_title_id, type); romfs != nullptr) {
        return romfs;
    }
    if (program_index == 0) {
        if (res_title_id != title_id) {
            if (auto romfs = OpenPatchedRomFS(title_id, type); romfs != nullptr) {
                return romfs;
            }
        }
        // Switch 2 Edition packages store the base Switch 2 program at base_tid + 1 (0400...8001)
        const u64 s2_tid = (GetBaseTitleID(title_id) & 0x00FFFFFFFFFFFFFFULL) | 0x0400000000000001ULL;
        if (auto romfs = OpenPatchedRomFS(s2_tid, type); romfs != nullptr) {
            return romfs;
        }
    }
    return nullptr;
}

VirtualFile RomFSFactory::Open(u64 title_id, StorageId storage, ContentRecordType type) const {
    const std::shared_ptr<NCA> res = GetEntry(title_id, storage, type);
    if (res == nullptr) {
        return nullptr;
    }

    return res->GetRomFS();
}

std::shared_ptr<NCA> RomFSFactory::GetEntry(u64 title_id, StorageId storage,
                                            ContentRecordType type) const {
    std::shared_ptr<NCA> res = nullptr;
    switch (storage) {
    case StorageId::None:
        res = content_provider.GetEntry(title_id, type);
        break;
    case StorageId::NandSystem:
        if (auto* nand = filesystem_controller.GetSystemNANDContents()) {
            res = nand->GetEntry(title_id, type);
        }
        break;
    case StorageId::NandUser:
        if (auto* nand = filesystem_controller.GetUserNANDContents()) {
            res = nand->GetEntry(title_id, type);
        }
        break;
    case StorageId::SdCard:
        if (auto* sdmc = filesystem_controller.GetSDMCContents()) {
            res = sdmc->GetEntry(title_id, type);
        }
        break;
    case StorageId::Host:
    case StorageId::GameCard:
    default:
        break;
    }

    // Fallback: If not found in the specified storage, check content_provider (e.g. NSP/XCI)
    if (res == nullptr) {
        res = content_provider.GetEntry(title_id, type);
    }

    // Do not blindly cross-fallback Data <-> Program here: Switch 2 Editions (e.g. Xenoblade DE/X)
    // have both a Program NCA at 0400...001 and a Data DLC NCA at 0100...B001/9001. Callers like
    // FSP_SRV::OpenDataStorageByDataId search all Data candidates first before trying Program.

    return res;
}

} // namespace FileSys
