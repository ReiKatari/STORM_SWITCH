// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2018 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <regex>
#include <vector>

#include "common/common_types.h"
#include "core/core.h"
#include "core/file_sys/common_funcs.h"
#include "core/file_sys/content_archive.h"
#include "core/file_sys/control_metadata.h"
#include "core/file_sys/nca_metadata.h"
#include "core/file_sys/partition_filesystem.h"
#include "core/file_sys/patch_manager.h"
#include "core/file_sys/registered_cache.h"
#include "core/file_sys/romfs.h"
#include "core/file_sys/romfs_factory.h"
#include "core/file_sys/submission_package.h"
#include "core/hle/kernel/k_process.h"
#include "core/hle/service/filesystem/filesystem.h"
#include "core/loader/deconstructed_rom_directory.h"
#include "core/loader/nca.h"
#include "core/loader/nsp.h"

namespace Loader {

AppLoader_NSP::AppLoader_NSP(FileSys::VirtualFile file_,
                             const Service::FileSystem::FileSystemController& fsc,
                             const FileSys::ContentProvider& content_provider, u64 program_id,
                             std::size_t program_index)
    : AppLoader(file_), nsp(std::make_unique<FileSys::NSP>(file_, program_id, program_index)) {

    if (nsp->GetStatus() != ResultStatus::Success) {
        return;
    }

    if (nsp->IsExtractedType()) {
        secondary_loader = std::make_unique<AppLoader_DeconstructedRomDirectory>(nsp->GetExeFS(), false);
    } else {
        // In multi-content / 1G+1U containers, prefer the Update Control NCA (TitleID with bit 0x800)
        // so that the title, version (e.g. 1.0.10 / 655360), and icon reflect the latest content.
        u64 base_tid = FileSys::GetBaseTitleID(nsp->GetProgramTitleID());
        if (base_tid == 0) {
            for (const auto& nca_item : nsp->GetNCAsCollapsed()) {
                if (nca_item && nca_item->GetTitleId() != 0) {
                    const u64 cand = FileSys::GetBaseTitleID(nca_item->GetTitleId());
                    if (cand != 0) {
                        base_tid = cand;
                        break;
                    }
                }
            }
        }
        if (base_tid == 0 && file_) {
            std::regex id_regex(R"([0-9a-fA-F]{13}000)");
            std::smatch match;
            const std::string fname = file_->GetName();
            if (std::regex_search(fname, match, id_regex)) {
                try {
                    base_tid = std::stoull(match.str(), nullptr, 16);
                } catch (const std::exception& e) {
                    LOG_DEBUG(Loader, "Failed to parse base title ID '{}' from NSP '{}': {}",
                              match.str(), fname, e.what());
                }
            }
        }
        const u64 update_tid = FileSys::GetUpdateTitleID(base_tid);

        auto control_nca = nsp->GetNCA(update_tid, FileSys::ContentRecordType::Control);
        if (control_nca == nullptr || control_nca->GetStatus() != ResultStatus::Success) {
            control_nca = nsp->GetNCA(base_tid, FileSys::ContentRecordType::Control);
        }
        if (control_nca == nullptr || control_nca->GetStatus() != ResultStatus::Success) {
            for (const auto& nca_item : nsp->GetNCAsCollapsed()) {
                if (nca_item && nca_item->GetType() == FileSys::NCAContentType::Control &&
                    nca_item->GetStatus() == ResultStatus::Success) {
                    if ((nca_item->GetTitleId() & 0x800) != 0) {
                        control_nca = nca_item;
                        break;
                    }
                    if (!control_nca) {
                        control_nca = nca_item;
                    }
                }
            }
        }

        if (control_nca != nullptr && control_nca->GetStatus() == ResultStatus::Success) {
            std::tie(nacp_file, icon_file) = [&content_provider, &control_nca, &fsc, base_tid] {
                const u64 target_tid = (base_tid != 0) ? base_tid : FileSys::GetBaseTitleID(control_nca->GetTitleId());
                const FileSys::PatchManager pm{target_tid, fsc, content_provider};
                return pm.ParseControlNCA(*control_nca);
            }();
        }

        std::shared_ptr<FileSys::NCA> base_program_nca = nullptr;
        const u64 exact_prog_tid = nsp->GetProgramTitleID();
        if (exact_prog_tid != 0) {
            auto cand = nsp->GetNCA(exact_prog_tid, FileSys::ContentRecordType::Program);
            if (cand && cand->GetStatus() == ResultStatus::Success) {
                base_program_nca = cand;
            }
        }
        if (!base_program_nca && base_tid != 0 && base_tid != exact_prog_tid) {
            auto cand = nsp->GetNCA(base_tid, FileSys::ContentRecordType::Program);
            if (cand && cand->GetStatus() == ResultStatus::Success) {
                base_program_nca = cand;
            }
        }
        if (!base_program_nca) {
            for (const auto& nca_item : nsp->GetNCAsCollapsed()) {
                if (nca_item && nca_item->GetType() == FileSys::NCAContentType::Program &&
                    FileSys::IsSwitch2TitleID(nca_item->GetTitleId()) &&
                    (nca_item->GetTitleId() & 0x800) == 0 &&
                    nca_item->GetStatus() == ResultStatus::Success) {
                    base_program_nca = nca_item;
                    break;
                }
            }
        }
        if (!base_program_nca) {
            for (const auto& nca_item : nsp->GetNCAsCollapsed()) {
                if (nca_item && nca_item->GetType() == FileSys::NCAContentType::Program &&
                    (nca_item->GetTitleId() & 0x800) == 0 &&
                    nca_item->GetStatus() == ResultStatus::Success) {
                    base_program_nca = nca_item;
                    break;
                }
            }
        }
        if (!base_program_nca) {
            for (const auto& nca_item : nsp->GetNCAsCollapsed()) {
                if (nca_item && nca_item->GetType() == FileSys::NCAContentType::Program &&
                    nca_item->GetStatus() == ResultStatus::Success) {
                    base_program_nca = nca_item;
                    break;
                }
            }
        }
        if (!base_program_nca) {
            base_program_nca = nsp->GetNCA(nsp->GetProgramTitleID(), FileSys::ContentRecordType::Program);
        }
        if (base_program_nca != nullptr && base_program_nca->GetBaseFile() != nullptr) {
            secondary_loader = std::make_unique<AppLoader_NCA>(base_program_nca->GetBaseFile());
        }
    }
}

AppLoader_NSP::~AppLoader_NSP() = default;

FileType AppLoader_NSP::IdentifyType(const FileSys::VirtualFile& nsp_file) {
    if (nsp_file == nullptr) {
        return FileType::Error;
    }
    const auto pfs = std::make_shared<FileSys::PartitionFilesystem>(nsp_file);
    if (pfs->GetStatus() != ResultStatus::Success) {
        return FileType::Error;
    }

    const bool is_nsz = nsp_file->GetName().ends_with(".nsz") || nsp_file->GetName().ends_with(".NSZ");
    const FileType return_type = is_nsz ? FileType::NSZ : FileType::NSP;

    if (FileSys::IsDirectoryExeFS(pfs)) {
        return return_type;
    }

    for (const auto& entry : pfs->GetFiles()) {
        if (entry == nullptr) {
            continue;
        }

        const auto& name = entry->GetName();
        if (name.size() >= 4 && (name.substr(name.size() - 4) == ".nca" || name.substr(name.size() - 4) == ".ncz")) {
            return return_type;
        }
    }

    return FileType::Error;
}

AppLoader_NSP::LoadResult AppLoader_NSP::Load(Kernel::KProcess& process, Core::System& system) {
    if (is_loaded) {
        return {ResultStatus::ErrorAlreadyLoaded, {}};
    }

    auto title_id = nsp->GetProgramTitleID();
    if (!nsp->IsExtractedType()) {
        if ((title_id & 0x800) != 0 || (title_id & 0xFFF) != 0) {
            title_id = title_id & 0xFFFFFFFFFFFFF000ULL;
        }
        if (title_id == 0) {
            for (const auto& nca_item : nsp->GetNCAsCollapsed()) {
                if (nca_item && nca_item->GetTitleId() != 0) {
                    if ((nca_item->GetTitleId() & 0xFFF) == 0 && (nca_item->GetTitleId() & 0x800) == 0 &&
                        nca_item->GetType() == FileSys::NCAContentType::Program) {
                        title_id = nca_item->GetTitleId();
                        break;
                    }
                }
            }
        }
        if (title_id == 0) {
            for (const auto& nca_item : nsp->GetNCAsCollapsed()) {
                if (nca_item && nca_item->GetTitleId() != 0) {
                    title_id = (nca_item->GetTitleId() & 0xFFFFFFFFFFFFE000ULL);
                    break;
                }
            }
        }
    }

    const auto nsp_status = nsp->GetStatus();
    if (nsp_status != ResultStatus::Success && nsp->GetNCAsCollapsed().empty()) {
        return {nsp_status, {}};
    }

    const auto nsp_program_status = nsp->GetProgramStatus();
    if (nsp_program_status != ResultStatus::Success &&
        nsp_program_status != ResultStatus::ErrorMissingBKTRBaseRomFS) {
        if (!secondary_loader) {
            bool has_bootable_nca = false;
            for (const auto& nca_item : nsp->GetNCAsCollapsed()) {
                if (nca_item && nca_item->GetType() == FileSys::NCAContentType::Program &&
                    (nca_item->GetStatus() == ResultStatus::Success ||
                     nca_item->GetStatus() == ResultStatus::ErrorMissingBKTRBaseRomFS)) {
                    has_bootable_nca = true;
                    break;
                }
            }
            if (!has_bootable_nca) {
                return {nsp_program_status, {}};
            }
        }
    }

    if (!nsp->IsExtractedType() && secondary_loader == nullptr) {
        auto program_nca = nsp->GetNCA(title_id, FileSys::ContentRecordType::Program);
        if (program_nca == nullptr || program_nca->GetStatus() != ResultStatus::Success) {
            // Prefer base program NCA (!IsUpdate() && (tid & 0x800) == 0) with status Success over update NCA
            for (const auto& nca_item : nsp->GetNCAsCollapsed()) {
                if (nca_item && nca_item->GetType() == FileSys::NCAContentType::Program &&
                    !nca_item->IsUpdate() &&
                    (nca_item->GetTitleId() & 0x800) == 0 &&
                    nca_item->GetStatus() == ResultStatus::Success) {
                    program_nca = nca_item;
                    break;
                }
            }
        }
        if (program_nca == nullptr || program_nca->GetStatus() != ResultStatus::Success) {
            // Fallback across all collapsed NCAs in the container for any base program NCA with status Success
            for (const auto& nca_item : nsp->GetNCAsCollapsed()) {
                if (nca_item && nca_item->GetType() == FileSys::NCAContentType::Program &&
                    !nca_item->IsUpdate() &&
                    nca_item->GetStatus() == ResultStatus::Success) {
                    program_nca = nca_item;
                    break;
                }
            }
        }

        if (program_nca != nullptr) {
            secondary_loader = std::make_unique<AppLoader_NCA>(program_nca->GetBaseFile());
        } else {
            // Try any NCA with valid ExeFS
            for (const auto& nca_item : nsp->GetNCAsCollapsed()) {
                if (nca_item && nca_item->GetExeFS() != nullptr) {
                    secondary_loader = std::make_unique<AppLoader_NCA>(nca_item->GetBaseFile());
                    break;
                }
            }
        }

        if (secondary_loader == nullptr) {
            if (!Core::Crypto::KeyManager::KeyFileExists(false)) {
                return {ResultStatus::ErrorMissingProductionKeyFile, {}};
            }
            return {ResultStatus::ErrorNSPMissingProgramNCA, {}};
        }
    }

    // Register all embedded NCAs (DLCs, updates) from this NSP container into the FrontendManual provider
    // before secondary_loader->Load so PatchManager::PatchExeFS sees embedded updates/DLCs.
    if (nsp && !nsp->IsExtractedType()) {
        auto* manual_provider = const_cast<FileSys::ContentProvider*>(
            system.GetContentProviderUnion().GetSlotProvider(FileSys::ContentProviderUnionSlot::FrontendManual));
        auto* manual = static_cast<FileSys::ManualContentProvider*>(manual_provider);
        if (manual) {
            std::map<u64, u32> versions;
            std::map<u64, std::string> version_strings;
            for (const auto& [map_tid, type_map] : nsp->GetNCAs()) {
                for (const auto& [tt_rec, nca_item] : type_map) {
                    if (!nca_item) continue;
                    const auto [t_type, rec_type] = tt_rec;
                    if (t_type == FileSys::TitleType::Update && rec_type == FileSys::ContentRecordType::Meta) {
                        const auto subdirs = nca_item->GetSubdirectories();
                        if (!subdirs.empty()) {
                            for (const auto& inner_file : subdirs[0]->GetFiles()) {
                                if (inner_file->GetExtension() == "cnmt") {
                                    const FileSys::CNMT cnmt(inner_file);
                                    versions[cnmt.GetTitleID()] = cnmt.GetTitleVersion();
                                    break;
                                }
                            }
                        }
                    } else if (t_type == FileSys::TitleType::Update && rec_type == FileSys::ContentRecordType::Control) {
                        const auto romfs = nca_item->GetRomFS();
                        if (romfs) {
                            const auto extracted = FileSys::ExtractRomFS(romfs);
                            if (extracted) {
                                auto ctrl_nacp_file = extracted->GetFile("control.nacp");
                                if (!ctrl_nacp_file) ctrl_nacp_file = extracted->GetFile("Control.nacp");
                                if (ctrl_nacp_file) {
                                    const FileSys::NACP nacp(ctrl_nacp_file);
                                    version_strings[map_tid] = nacp.GetVersionString();
                                }
                            }
                        }
                    }
                }
            }

            for (const auto& [map_tid, type_map] : nsp->GetNCAs()) {
                for (const auto& [tt_rec, nca_item] : type_map) {
                    if (!nca_item || nca_item->GetBaseFile() == nullptr) {
                        continue;
                    }
                    const u64 nca_tid = (map_tid != 0) ? map_tid : nca_item->GetTitleId();
                    if (nca_tid == 0) {
                        continue;
                    }
                    const auto [t_type, rec_type] = tt_rec;
                    if (t_type == FileSys::TitleType::Update) {
                        const u64 update_nca_tid = (nca_tid & 0x800) != 0 ? nca_tid : (nca_tid | 0x800ULL);
                        u32 ver = versions.count(update_nca_tid) ? versions[update_nca_tid] : (versions.count(nca_tid) ? versions[nca_tid] : 0);
                        const std::string& ver_str = version_strings.count(update_nca_tid) ? version_strings[update_nca_tid] : (version_strings.count(nca_tid) ? version_strings[nca_tid] : "");
                        manual->AddEntryWithVersion(t_type, rec_type, update_nca_tid, ver, ver_str, nca_item->GetBaseFile());
                    } else if (t_type == FileSys::TitleType::AOC) {
                        manual->AddEntry(t_type, rec_type, nca_tid, nca_item->GetBaseFile());
                    } else {
                        const u64 base_nca_tid = nca_tid & 0xFFFFFFFFFFFFF000ULL;
                        manual->AddEntry(t_type, rec_type, base_nca_tid, nca_item->GetBaseFile());
                    }
                    LOG_INFO(Loader, "Registered container NCA into ManualContentProvider: tid={:016X}, type={}, rec_type={}",
                             nca_tid, static_cast<int>(t_type), static_cast<int>(rec_type));
                }
            }
        }
    }

    auto result = secondary_loader ? secondary_loader->Load(process, system)
                                   : LoadResult{ResultStatus::ErrorNSPMissingProgramNCA, {}};
    if (result.first != ResultStatus::Success) {
        LOG_WARNING(Loader, "secondary_loader->Load returned {}, trying fallback across all collapsed NCAs...", result.first);
        for (const auto& nca_item : nsp->GetNCAsCollapsed()) {
            if (nca_item && nca_item->GetType() == FileSys::NCAContentType::Program &&
                (nca_item->GetTitleId() & 0x800) == 0 &&
                nca_item->GetStatus() == ResultStatus::Success &&
                nca_item->GetExeFS() != nullptr) {
                AppLoader_NCA fallback_loader(nca_item->GetBaseFile());
                const auto fallback_res = fallback_loader.Load(process, system);
                if (fallback_res.first == ResultStatus::Success) {
                    secondary_loader = std::make_unique<AppLoader_NCA>(nca_item->GetBaseFile());
                    result = fallback_res;
                    break;
                }
            }
        }
        if (result.first != ResultStatus::Success) {
            for (const auto& nca_item : nsp->GetNCAsCollapsed()) {
                if (nca_item && nca_item->GetExeFS() != nullptr &&
                    nca_item->GetStatus() == ResultStatus::Success) {
                    AppLoader_NCA fallback_loader(nca_item->GetBaseFile());
                    const auto fallback_res = fallback_loader.Load(process, system);
                    if (fallback_res.first == ResultStatus::Success) {
                        secondary_loader = std::make_unique<AppLoader_NCA>(nca_item->GetBaseFile());
                        result = fallback_res;
                        break;
                    }
                }
            }
        }
    }

    if (result.first != ResultStatus::Success) {
        return result;
    }

    u64 program_id{};
    ReadProgramId(program_id);
    if (program_id == 0 && nsp) {
        program_id = nsp->GetProgramTitleID();
    }
    const u64 base_program_id = FileSys::GetBaseTitleID(program_id);

    system.GetFileSystemController().RegisterProcess(
        process.GetProcessId(), base_program_id,
        std::make_shared<FileSys::RomFSFactory>(*this, system.GetContentProvider(),
                                                system.GetFileSystemController()));

    FileSys::VirtualFile update_raw;
    if (ReadUpdateRaw(update_raw) == ResultStatus::Success && update_raw != nullptr) {
        system.GetFileSystemController().SetPackedUpdate(process.GetProcessId(),
                                                         std::move(update_raw));
    }

    is_loaded = true;
    return result;
}

ResultStatus AppLoader_NSP::VerifyIntegrity(std::function<bool(size_t, size_t)> progress_callback) {
    // Extracted-type NSPs can't be verified.
    if (nsp->IsExtractedType()) {
        return ResultStatus::ErrorIntegrityVerificationNotImplemented;
    }

    // Get list of all NCAs.
    const auto ncas = nsp->GetNCAsCollapsed();

    size_t total_size = 0;
    size_t processed_size = 0;

    // Loop over NCAs, collecting the total size to verify.
    for (const auto& nca : ncas) {
        total_size += nca->GetBaseFile()->GetSize();
    }

    // Loop over NCAs again, verifying each.
    for (const auto& nca : ncas) {
        AppLoader_NCA loader_nca(nca->GetBaseFile());

        const auto NcaProgressCallback = [&](size_t nca_processed_size, size_t nca_total_size) {
            return progress_callback(processed_size + nca_processed_size, total_size);
        };

        const auto verification_result = loader_nca.VerifyIntegrity(NcaProgressCallback);
        if (verification_result != ResultStatus::Success) {
            return verification_result;
        }

        processed_size += nca->GetBaseFile()->GetSize();
    }

    return ResultStatus::Success;
}

ResultStatus AppLoader_NSP::ReadRomFS(FileSys::VirtualFile& out_file) {
    if (nsp == nullptr) {
        return ResultStatus::ErrorNotInitialized;
    }
    // 1. Try base program NCA RomFS
    auto base_nca = nsp->GetNCA(nsp->GetProgramTitleID(), FileSys::ContentRecordType::Program);
    if (base_nca != nullptr && base_nca->GetStatus() == ResultStatus::Success && base_nca->GetRomFS() != nullptr) {
        out_file = base_nca->GetRomFS();
        return ResultStatus::Success;
    }
    // 2. Try any base program NCA (title ID not ending in 0x800) with valid RomFS
    for (const auto& nca_item : nsp->GetNCAsCollapsed()) {
        if (nca_item && nca_item->GetType() == FileSys::NCAContentType::Program &&
            (nca_item->GetTitleId() & 0x800) == 0 &&
            nca_item->GetStatus() == ResultStatus::Success &&
            nca_item->GetRomFS() != nullptr) {
            out_file = nca_item->GetRomFS();
            return ResultStatus::Success;
        }
    }
    // 3. Try any program NCA with valid RomFS
    for (const auto& nca_item : nsp->GetNCAsCollapsed()) {
        if (nca_item && nca_item->GetType() == FileSys::NCAContentType::Program &&
            nca_item->GetStatus() == ResultStatus::Success &&
            nca_item->GetRomFS() != nullptr) {
            out_file = nca_item->GetRomFS();
            return ResultStatus::Success;
        }
    }
    // 4. Fallback to secondary loader
    if (secondary_loader) {
        return secondary_loader->ReadRomFS(out_file);
    }
    return ResultStatus::ErrorNoRomFS;
}

ResultStatus AppLoader_NSP::ReadUpdateRaw(FileSys::VirtualFile& out_file) {
    if (nsp->IsExtractedType()) {
        return ResultStatus::ErrorNoPackedUpdate;
    }

    const auto read = nsp->GetNCAFile(FileSys::GetUpdateTitleID(nsp->GetProgramTitleID()),
                                      FileSys::ContentRecordType::Program);

    if (read != nullptr) {
        const auto nca_test = std::make_shared<FileSys::NCA>(read);
        if (nca_test->GetStatus() == ResultStatus::Success ||
            nca_test->GetStatus() == ResultStatus::ErrorMissingBKTRBaseRomFS) {
            out_file = read;
            return ResultStatus::Success;
        }
    }

    // Fallback: search across all collapsed NCAs in the 1G+1U container for update NCA
    for (const auto& nca_item : nsp->GetNCAsCollapsed()) {
        if (nca_item && nca_item->GetType() == FileSys::NCAContentType::Program &&
            ((nca_item->GetTitleId() & 0x800) != 0 ||
             nca_item->GetStatus() == ResultStatus::ErrorMissingBKTRBaseRomFS)) {
            out_file = nca_item->GetBaseFile();
            return ResultStatus::Success;
        }
    }

    return ResultStatus::ErrorNoPackedUpdate;
}

std::shared_ptr<FileSys::NCA> AppLoader_NSP::GetNCA() const {
    if (nsp == nullptr) {
        return nullptr;
    }
    auto base_nca = nsp->GetNCA(nsp->GetProgramTitleID(), FileSys::ContentRecordType::Program);
    if (base_nca != nullptr && base_nca->GetRomFS() != nullptr) {
        return base_nca;
    }
    for (const auto& nca_item : nsp->GetNCAsCollapsed()) {
        if (nca_item && nca_item->GetType() == FileSys::NCAContentType::Program &&
            (nca_item->GetTitleId() & 0x800) == 0 &&
            nca_item->GetRomFS() != nullptr) {
            return nca_item;
        }
    }
    for (const auto& nca_item : nsp->GetNCAsCollapsed()) {
        if (nca_item && nca_item->GetType() == FileSys::NCAContentType::Program &&
            nca_item->GetRomFS() != nullptr) {
            return nca_item;
        }
    }
    return base_nca != nullptr ? base_nca : nsp->GetNCA(nsp->GetProgramTitleID(), FileSys::ContentRecordType::Program);
}

ResultStatus AppLoader_NSP::ReadProgramId(u64& out_program_id) {
    out_program_id = nsp->GetProgramTitleID();
    if (out_program_id == 0) {
        for (const auto& nca_item : nsp->GetNCAsCollapsed()) {
            if (nca_item && nca_item->GetType() == FileSys::NCAContentType::Program &&
                nca_item->GetTitleId() != 0 &&
                (nca_item->GetTitleId() & 0x800) == 0 &&
                (nca_item->GetTitleId() & 0xFFF) == 0) {
                out_program_id = nca_item->GetTitleId();
                return ResultStatus::Success;
            }
        }
        for (const auto& nca_item : nsp->GetNCAsCollapsed()) {
            if (nca_item && nca_item->GetTitleId() != 0) {
                out_program_id = nca_item->GetTitleId();
                return ResultStatus::Success;
            }
        }
        if (file) {
            std::regex id_regex(R"((?:0100|0400)[0-9a-fA-F]{12})");
            std::smatch match;
            const std::string fname = file->GetName();
            if (std::regex_search(fname, match, id_regex)) {
                try {
                    out_program_id = std::stoull(match.str(), nullptr, 16);
                    return ResultStatus::Success;
                } catch (const std::exception& e) {
                    LOG_DEBUG(Loader, "Failed to parse fallback program ID '{}' from NSP '{}': {}",
                              match.str(), fname, e.what());
                }
            }
        }
        return ResultStatus::ErrorNotInitialized;
    }
    return ResultStatus::Success;
}

ResultStatus AppLoader_NSP::ReadProgramIds(std::vector<u64>& out_program_ids) {
    out_program_ids = nsp->GetProgramTitleIDs();
    if (out_program_ids.empty()) {
        u64 pid = 0;
        if (ReadProgramId(pid) == ResultStatus::Success && pid != 0) {
            out_program_ids.push_back(pid);
        }
    }
    return ResultStatus::Success;
}

ResultStatus AppLoader_NSP::ReadIcon(std::vector<u8>& buffer) {
    if (icon_file == nullptr) {
        return ResultStatus::ErrorNoControl;
    }

    buffer = icon_file->ReadAllBytes();
    return ResultStatus::Success;
}

ResultStatus AppLoader_NSP::ReadTitle(std::string& title) {
    if (nacp_file == nullptr) {
        return ResultStatus::ErrorNoControl;
    }

    title = nacp_file->GetApplicationName();
    return ResultStatus::Success;
}

ResultStatus AppLoader_NSP::ReadControlData(FileSys::NACP& nacp) {
    if (nacp_file == nullptr) {
        return ResultStatus::ErrorNoControl;
    }

    nacp = *nacp_file;
    return ResultStatus::Success;
}

ResultStatus AppLoader_NSP::ReadManualRomFS(FileSys::VirtualFile& out_file) {
    const auto nca =
        nsp->GetNCA(nsp->GetProgramTitleID(), FileSys::ContentRecordType::HtmlDocument);
    if (nsp->GetStatus() != ResultStatus::Success || nca == nullptr) {
        return ResultStatus::ErrorNoRomFS;
    }

    out_file = nca->GetRomFS();
    return out_file == nullptr ? ResultStatus::ErrorNoRomFS : ResultStatus::Success;
}

ResultStatus AppLoader_NSP::ReadBanner(std::vector<u8>& buffer) {
    return secondary_loader->ReadBanner(buffer);
}

ResultStatus AppLoader_NSP::ReadLogo(std::vector<u8>& buffer) {
    return secondary_loader->ReadLogo(buffer);
}

ResultStatus AppLoader_NSP::ReadNSOModules(Modules& modules) {
    return secondary_loader->ReadNSOModules(modules);
}

} // namespace Loader
