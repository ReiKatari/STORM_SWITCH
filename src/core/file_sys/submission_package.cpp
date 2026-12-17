// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2018 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <cstring>
#include <set>

#include <fmt/ostream.h>

#include "common/hex_util.h"
#include "common/logging.h"
#include "core/crypto/key_manager.h"
#include "core/file_sys/common_funcs.h"
#include "core/file_sys/content_archive.h"
#include "core/file_sys/nca_metadata.h"
#include "core/file_sys/partition_filesystem.h"
#include "core/file_sys/program_metadata.h"
#include "core/file_sys/submission_package.h"
#include "core/file_sys/ncz_virtual_file.h"
#include "core/loader/loader.h"

namespace FileSys {

NSP::NSP(VirtualFile file_, u64 title_id_, std::size_t program_index_)
    : file(std::move(file_)), expected_program_id(title_id_),
      program_index(program_index_), status{Loader::ResultStatus::Success},
      pfs(std::make_shared<PartitionFilesystem>(file)), keys{Core::Crypto::KeyManager::Instance()} {
    if (pfs->GetStatus() != Loader::ResultStatus::Success) {
        status = pfs->GetStatus();
        return;
    }

    const auto files = pfs->GetFiles();

    const bool has_nca_entries = std::any_of(files.begin(), files.end(), [](const VirtualFile& f) {
        if (!f) {
            return false;
        }
        const auto ext = f->GetExtension();
        return ext == "nca" || ext == "ncz" || ext == "NCA" || ext == "NCZ";
    });
    if (IsDirectoryExeFS(pfs) && !has_nca_entries) {
        extracted = true;
        InitializeExeFSAndRomFS(files);
        return;
    }

    SetTicketKeys(files);
    ReadNCAs(files);
}

NSP::~NSP() = default;

Loader::ResultStatus NSP::GetStatus() const {
    return status;
}

Loader::ResultStatus NSP::GetProgramStatus() const {
    if (IsExtractedType() && GetExeFS() != nullptr && FileSys::IsDirectoryExeFS(GetExeFS())) {
        return Loader::ResultStatus::Success;
    }

    const auto iter = program_status.find(GetProgramTitleID());
    if (iter == program_status.end())
        return Loader::ResultStatus::ErrorNSPMissingProgramNCA;
    return iter->second;
}

u64 NSP::GetProgramTitleID() const {
    if (IsExtractedType()) {
        return GetExtractedTitleID() + program_index;
    }

    auto program_id = expected_program_id;
    // Preserve exact Switch 2 Edition program IDs (e.g. 0400453019AA8001, 0400E95004038001)
    // when present in program_status; only strip low 12 bits if it's an update/non-existent ID.
    if (program_id != 0 &&
        ((program_id & 0x800) != 0 ||
         ((program_id & 0xFFF) != 0 && program_status.find(program_id) == program_status.end()))) {
        program_id = program_id & 0xFFFFFFFFFFFFF000ULL;
    }
    if (program_id == 0 || program_status.find(program_id) == program_status.end()) {
        // Priority 1: Switch 2 Edition primary programs (0400... with non-update bit)
        for (const auto& [tid, st] : program_status) {
            if (IsSwitch2TitleID(tid) && (tid & 0x800) == 0 && (tid & 0xFFF) == 0) {
                program_id = tid;
                break;
            }
        }
        if (program_id == 0) {
            for (const auto& [tid, st] : program_status) {
                if (IsSwitch2TitleID(tid) && (tid & 0x800) == 0) {
                    program_id = tid;
                    break;
                }
            }
        }
        // Priority 2: Standard Switch 1 base program (tid & 0xFFF) == 0
        if (program_id == 0) {
            for (const auto& [tid, st] : program_status) {
                if ((tid & 0xFFF) == 0 && (tid & 0x800) == 0) {
                    program_id = tid;
                    break;
                }
            }
        }
        // Priority 3: Any non-update program
        if (program_id == 0) {
            for (const auto& [tid, st] : program_status) {
                if ((tid & 0x800) == 0) {
                    program_id = tid;
                    break;
                }
            }
        }
        if (program_id == 0 && !program_status.empty()) {
            program_id = program_status.begin()->first;
        }
    }

    program_id = program_id + program_index;
    if (program_status.find(program_id) != program_status.end()) {
        return program_id;
    }

    const auto ids = GetProgramTitleIDs();
    const auto iter_s2 = std::find_if(ids.begin(), ids.end(), [](u64 tid) {
        return IsSwitch2TitleID(tid) && (tid & 0x800) == 0;
    });
    if (iter_s2 != ids.end()) {
        return *iter_s2;
    }
    const auto iter =
        std::find_if(ids.begin(), ids.end(), [](u64 tid) { return (tid & 0xFFF) == 0 && (tid & 0x800) == 0; });
    if (iter != ids.end()) {
        return *iter;
    }
    const auto iter2 =
        std::find_if(ids.begin(), ids.end(), [](u64 tid) { return (tid & 0x800) == 0; });
    return iter2 == ids.end() ? 0 : *iter2;
}

u64 NSP::GetExtractedTitleID() const {
    if (GetExeFS() == nullptr || !IsDirectoryExeFS(GetExeFS())) {
        return 0;
    }

    ProgramMetadata meta;
    if (meta.Load(GetExeFS()->GetFile("main.npdm")) == Loader::ResultStatus::Success) {
        return meta.GetTitleID();
    } else {
        return 0;
    }
}

std::vector<u64> NSP::GetProgramTitleIDs() const {
    if (IsExtractedType()) {
        return {GetExtractedTitleID()};
    }

    std::vector<u64> out{program_ids.cbegin(), program_ids.cend()};
    return out;
}

bool NSP::IsExtractedType() const {
    return extracted;
}

VirtualFile NSP::GetRomFS() const {
    return romfs;
}

VirtualDir NSP::GetExeFS() const {
    return exefs;
}

std::vector<std::shared_ptr<NCA>> NSP::GetNCAsCollapsed() const {
    if (extracted)
        LOG_WARNING(Service_FS, "called on an NSP that is of type extracted.");
    std::vector<std::shared_ptr<NCA>> out;
    for (const auto& map : ncas) {
        for (const auto& inner_map : map.second)
            out.push_back(inner_map.second);
    }
    return out;
}

std::multimap<u64, std::shared_ptr<NCA>> NSP::GetNCAsByTitleID() const {
    if (extracted)
        LOG_WARNING(Service_FS, "called on an NSP that is of type extracted.");
    std::multimap<u64, std::shared_ptr<NCA>> out;
    for (const auto& map : ncas) {
        for (const auto& inner_map : map.second)
            out.emplace(map.first, inner_map.second);
    }
    return out;
}

std::map<u64, std::map<std::pair<TitleType, ContentRecordType>, std::shared_ptr<NCA>>>
NSP::GetNCAs() const {
    return ncas;
}

std::shared_ptr<NCA> NSP::GetNCA(u64 title_id, ContentRecordType type, TitleType title_type) const {
    if (extracted)
        LOG_WARNING(Service_FS, "called on an NSP that is of type extracted.");

    const auto title_id_iter = ncas.find(title_id);
    if (title_id_iter == ncas.end())
        return nullptr;

    const auto type_iter = title_id_iter->second.find({title_type, type});
    if (type_iter != title_id_iter->second.end())
        return type_iter->second;

    // Fallback: search across all title types registered for this title_id
    for (const auto& [tt_pair, nca_ptr] : title_id_iter->second) {
        if (tt_pair.second == type && nca_ptr != nullptr) {
            return nca_ptr;
        }
    }

    return nullptr;
}

VirtualFile NSP::GetNCAFile(u64 title_id, ContentRecordType type, TitleType title_type) const {
    if (extracted)
        LOG_WARNING(Service_FS, "called on an NSP that is of type extracted.");
    const auto nca = GetNCA(title_id, type, title_type);
    if (nca != nullptr)
        return nca->GetBaseFile();
    return nullptr;
}

std::vector<VirtualFile> NSP::GetFiles() const {
    return pfs->GetFiles();
}

std::vector<VirtualDir> NSP::GetSubdirectories() const {
    return pfs->GetSubdirectories();
}

std::string NSP::GetName() const {
    return file->GetName();
}

VirtualDir NSP::GetParentDirectory() const {
    return file->GetContainingDirectory();
}

void NSP::SetTicketKeys(const std::vector<VirtualFile>& files) {
    for (const auto& ticket_file : files) {
        if (ticket_file == nullptr) {
            continue;
        }

        const auto ext = ticket_file->GetExtension();
        if (ext != "tik" && ext != "TIK") {
            continue;
        }

        auto ticket = Core::Crypto::Ticket::Read(ticket_file);
        if (!keys.AddTicket(ticket)) {
            LOG_WARNING(Common_Filesystem, "Could not load NSP ticket {}", ticket_file->GetName());
            continue;
        }
    }
}

void NSP::InitializeExeFSAndRomFS(const std::vector<VirtualFile>& files) {
    exefs = pfs;

    const auto iter = std::find_if(files.begin(), files.end(), [](const VirtualFile& entry) {
        return entry->GetName().rfind(".romfs") != std::string::npos;
    });

    if (iter == files.end()) {
        return;
    }

    romfs = *iter;
}

static bool IsNczFile(const VirtualFile& file) {
    if (!file || file->GetSize() < 8) return false;
    const std::string& name = file->GetName();
    if (name.ends_with(".ncz") || name.ends_with(".NCZ")) return true;
    u64 magic = 0;
    constexpr u64 MAGIC_NCZBLOCK = 0x4B434F4C425A434E;
    constexpr u64 MAGIC_NCZSECTN = 0x4E544345535A434E;
    if (file->ReadObject(&magic, 0) == sizeof(magic)) {
        if (magic == MAGIC_NCZBLOCK || magic == MAGIC_NCZSECTN) return true;
    }
    if (file->GetSize() >= 0x4000) {
        constexpr std::size_t SEARCH_START = 0x3800;
        constexpr std::size_t SEARCH_LEN = 0x1000;
        std::vector<u8> search_buf(SEARCH_LEN);
        const std::size_t read_bytes = file->Read(search_buf.data(), SEARCH_LEN, SEARCH_START);
        for (std::size_t i = 0; i + sizeof(u64) <= read_bytes; ++i) {
            u64 candidate = 0;
            std::memcpy(&candidate, search_buf.data() + i, sizeof(u64));
            if (candidate == MAGIC_NCZSECTN || candidate == MAGIC_NCZBLOCK) {
                return true;
            }
        }
    }
    return false;
}

void NSP::ReadNCAs(const std::vector<VirtualFile>& files) {
    bool is_nsz_container = file->GetName().ends_with(".nsz") || file->GetName().ends_with(".xcz") || 
                            file->GetName().ends_with(".NSZ") || file->GetName().ends_with(".XCZ") ||
                            std::any_of(files.begin(), files.end(), [](const VirtualFile& f) {
                                return f && (f->GetName().ends_with(".ncz") || f->GetName().ends_with(".NCZ"));
                            });

    std::set<std::string> used_files;
    std::set<u64> repacked_base_program_tids;

    struct CandidateNca {
        VirtualFile raw_file;
        VirtualFile v_file;
        NcaHeaderSummary summary;
        mutable std::shared_ptr<NCA> nca;
        std::string name;
    };
    std::vector<CandidateNca> candidates;
    bool candidates_initialized = false;

    auto EnsureCandidates = [&]() {
        if (candidates_initialized) return;
        candidates_initialized = true;
        candidates.reserve(files.size());
        for (const auto& potential_file : files) {
            if (!potential_file) continue;
            const std::string name = potential_file->GetName();
            if (name.find(".cnmt.nca") != std::string::npos || name.find(".cnmt.ncz") != std::string::npos ||
                name.ends_with(".tik") || name.ends_with(".cert") || name.ends_with(".xml")) {
                continue;
            }
            VirtualFile temp_file = potential_file;
            if (is_nsz_container || name.ends_with(".ncz") || IsNczFile(temp_file)) {
                temp_file = std::make_shared<NCZVirtualFile>(temp_file);
            }
            // Peek only the 0..0x4000 uncompressed NCA header (0.01ms, zero ZSTD/solid stream decompression!)
            const NcaHeaderSummary summary = NCA::PeekHeaderSummary(temp_file);
            candidates.push_back({potential_file, temp_file, summary, nullptr, name});
        }
    };

    for (const auto& outer_file : files) {
        if (outer_file == nullptr) {
            continue;
        }

        std::string name_lower = outer_file->GetName();
        std::transform(name_lower.begin(), name_lower.end(), name_lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        bool is_cnmt_ncz = name_lower.ends_with(".cnmt.ncz");
        bool is_cnmt_nca = is_cnmt_ncz || (name_lower.size() >= 9 &&
                           name_lower.substr(name_lower.size() - 9) == ".cnmt.nca");

        const bool is_cnmt_name = is_cnmt_nca || is_cnmt_ncz || (name_lower.find(".cnmt.") != std::string::npos);
        // CNMT metadata archives are small (<10MB). Skip instantiating full NCAs on large game archives during metadata discovery.
        if (!is_cnmt_name && outer_file->GetSize() > 10 * 1024 * 1024) {
            continue;
        }

        VirtualFile file_to_use = outer_file;

        if (is_nsz_container || is_cnmt_ncz || IsNczFile(outer_file)) {
            file_to_use = std::make_shared<NCZVirtualFile>(outer_file);
        }

        const auto nca = std::make_shared<NCA>(file_to_use);
        if (nca->GetStatus() != Loader::ResultStatus::Success || nca->GetSubdirectories().empty()) {
            if (!is_cnmt_nca && nca->GetStatus() != Loader::ResultStatus::Success) {
                continue;
            }
            program_status[nca->GetTitleId()] = nca->GetStatus();
            continue;
        }

        if (!is_cnmt_nca && nca->GetType() != NCAContentType::Meta) {
            continue;
        }

        used_files.insert(outer_file->GetName());

        const auto section0 = nca->GetSubdirectories()[0];

        for (const auto& inner_file : section0->GetFiles()) {
            if (inner_file->GetExtension() != "cnmt") {
                continue;
            }

            const CNMT cnmt(inner_file);

            ncas[cnmt.GetTitleID()][{cnmt.GetType(), ContentRecordType::Meta}] = nca;

            if (cnmt.GetType() == TitleType::Application) {
                program_ids.insert(cnmt.GetTitleID() & 0xFFFFFFFFFFFFF000);
                if (program_status.find(cnmt.GetTitleID()) == program_status.end()) {
                    program_status[cnmt.GetTitleID()] = Loader::ResultStatus::Success;
                }
            }

            for (const auto& rec : cnmt.GetContentRecords()) {
                if (rec.type == ContentRecordType::DeltaFragment) {
                    continue;
                }

                const auto id_string = Common::HexToString(rec.nca_id, false);
                const auto upper_id = Common::HexToString(rec.nca_id, true);

                auto next_file = pfs->GetFile(fmt::format("{}.nca", id_string));
                if (next_file == nullptr) {
                    next_file = pfs->GetFile(fmt::format("{}.ncz", id_string));
                }
                if (next_file == nullptr) {
                    next_file = pfs->GetFile(fmt::format("{}.nca", upper_id));
                }
                if (next_file == nullptr) {
                    next_file = pfs->GetFile(fmt::format("{}.ncz", upper_id));
                }
                if (next_file == nullptr) {
                    next_file = pfs->GetFile(fmt::format("{}.NCA", upper_id));
                }
                if (next_file == nullptr) {
                    next_file = pfs->GetFile(fmt::format("{}.NCZ", upper_id));
                }

                // Check files list by case-insensitive name or hash substring before fallback
                if (next_file == nullptr) {
                    for (const auto& f : files) {
                        if (!f) continue;
                        const std::string fn = f->GetName();
                        if (fn.size() >= 32 && (fn.find(id_string) != std::string::npos ||
                                                fn.find(upper_id) != std::string::npos)) {
                            next_file = f;
                            break;
                        }
                    }
                }

                if (next_file != nullptr) {
                    used_files.insert(next_file->GetName());
                    if (is_nsz_container || next_file->GetName().ends_with(".ncz") || IsNczFile(next_file)) {
                        next_file = std::make_shared<NCZVirtualFile>(next_file);
                    }
                }

                if (next_file == nullptr) {
                    LOG_DEBUG(Service_FS, "NCA with ID {}.nca not found by name. Performing content-based fallback matching...", id_string);
                    EnsureCandidates();

                    NCAContentType expected_nca_type;
                    switch (rec.type) {
                        case ContentRecordType::Program:
                            expected_nca_type = NCAContentType::Program;
                            break;
                        case ContentRecordType::Meta:
                            expected_nca_type = NCAContentType::Meta;
                            break;
                        case ContentRecordType::Control:
                            expected_nca_type = NCAContentType::Control;
                            break;
                        case ContentRecordType::HtmlDocument:
                        case ContentRecordType::LegalInformation:
                            expected_nca_type = NCAContentType::Manual;
                            break;
                        case ContentRecordType::Data:
                            expected_nca_type = NCAContentType::Data;
                            break;
                        default:
                            expected_nca_type = NCAContentType::PublicData;
                            break;
                    }

                    auto MatchesType = [&](NCAContentType cand_type) -> bool {
                        if (cand_type == expected_nca_type) return true;
                        if (rec.type == ContentRecordType::Data && (cand_type == NCAContentType::Data || cand_type == NCAContentType::PublicData)) {
                            return true;
                        }
                        return false;
                    };

                    VirtualFile matched_file = nullptr;
                    std::shared_ptr<NCA> matched_cand_nca = nullptr;
                    std::string matched_cand_name;
                    const bool is_base_program_record =
                        (rec.type == ContentRecordType::Program && (cnmt.GetTitleID() & 0x800) == 0 && cnmt.GetType() != TitleType::Update);

                    const CandidateNca* best_cand = nullptr;
                    auto IsBetterProgramCandidate = [&](const CandidateNca& cand) -> bool {
                        if (best_cand == nullptr) {
                            return true;
                        }
                        const bool cur_has_update_id = (best_cand->summary.title_id != 0 && (best_cand->summary.title_id & 0xFFF) == 0x800);
                        const bool new_has_update_id = (cand.summary.title_id != 0 && (cand.summary.title_id & 0xFFF) == 0x800);
                        const bool cur_is_update = best_cand->summary.is_update || cur_has_update_id;
                        const bool new_is_update = cand.summary.is_update || new_has_update_id;

                        if (is_base_program_record) {
                            const bool cur_is_true_base = (!cur_is_update) && ((best_cand->summary.title_id == 0) || ((best_cand->summary.title_id & 0xFFF) == 0));
                            const bool new_is_true_base = (!new_is_update) && ((cand.summary.title_id == 0) || ((cand.summary.title_id & 0xFFF) == 0));
                            if (new_is_true_base != cur_is_true_base) {
                                return new_is_true_base;
                            }
                        } else if (rec.type == ContentRecordType::Program && (cnmt.GetType() == TitleType::Update || (cnmt.GetTitleID() & 0x800) != 0)) {
                            if (new_is_update != cur_is_update) {
                                return new_is_update;
                            }
                        }
                        const std::size_t cur_sz = best_cand->v_file ? best_cand->v_file->GetSize() : 0;
                        const std::size_t new_sz = cand.v_file ? cand.v_file->GetSize() : 0;
                        return new_sz > cur_sz;
                    };

                    const bool is_update_program_record =
                        (rec.type == ContentRecordType::Program && cnmt.GetType() == TitleType::Update);

                    // Pass 1: Exact Title ID + Content Type match
                    for (const auto& cand : candidates) {
                        if (used_files.contains(cand.name) || !cand.summary.valid) continue;
                        if (cand.summary.title_id == cnmt.GetTitleID() && MatchesType(cand.summary.type)) {
                            if (IsBetterProgramCandidate(cand)) {
                                best_cand = &cand;
                                if (!is_base_program_record && !is_update_program_record) {
                                    break;
                                }
                            }
                        }
                    }

                    // Pass 2: Base Title ID + Content Type match (matches DLCs and repacked 1G+1U titles)
                    if (best_cand == nullptr) {
                        for (const auto& cand : candidates) {
                            if (used_files.contains(cand.name) || !cand.summary.valid) continue;
                            const bool base_matches =
                                (FileSys::GetBaseTitleID(cand.summary.title_id) ==
                                 FileSys::GetBaseTitleID(cnmt.GetTitleID()));
                            if (base_matches && MatchesType(cand.summary.type)) {
                                if (IsBetterProgramCandidate(cand)) {
                                    best_cand = &cand;
                                    if (!is_base_program_record && !is_update_program_record) {
                                        break;
                                    }
                                }
                            }
                        }
                    }

                    // Pass 3: Exact Title ID match without strict type check
                    if (best_cand == nullptr) {
                        for (const auto& cand : candidates) {
                            if (used_files.contains(cand.name) || !cand.summary.valid) continue;
                            if (cand.summary.title_id == cnmt.GetTitleID()) {
                                if (IsBetterProgramCandidate(cand)) {
                                    best_cand = &cand;
                                    if (!is_base_program_record && !is_update_program_record) {
                                        break;
                                    }
                                }
                            }
                        }
                    }

                    // Pass 4: Generic Content Type match
                    if (best_cand == nullptr) {
                        for (const auto& cand : candidates) {
                            if (used_files.contains(cand.name) || !cand.summary.valid) continue;
                            if (MatchesType(cand.summary.type)) {
                                if (IsBetterProgramCandidate(cand)) {
                                    best_cand = &cand;
                                    if (!is_base_program_record && !is_update_program_record) {
                                        break;
                                    }
                                }
                            }
                        }
                    }

                    // Pass 5: Fallback matching by name / size heuristic when header keys are missing
                    if (best_cand == nullptr) {
                        for (const auto& cand : candidates) {
                            if (used_files.contains(cand.name) || cand.v_file == nullptr) continue;
                            const bool name_match = cand.name.find(id_string) != std::string::npos ||
                                                    cand.name.find(upper_id) != std::string::npos;
                            if (name_match || (rec.type == ContentRecordType::Program &&
                                               (cand.name.find("program") != std::string::npos ||
                                                cand.v_file->GetSize() > 100 * 1024 * 1024 ||
                                                candidates.size() == 1))) {
                                if (IsBetterProgramCandidate(cand)) {
                                    best_cand = &cand;
                                    if (!is_base_program_record && !is_update_program_record) {
                                        break;
                                    }
                                }
                            }
                        }
                    }

                    if (best_cand != nullptr) {
                        matched_file = best_cand->v_file;
                        matched_cand_name = best_cand->name;
                        if (!best_cand->nca && matched_file != nullptr) {
                            const auto ncz_cast = matched_file->IsNczFile()
                                                      ? std::static_pointer_cast<NCZVirtualFile>(matched_file)
                                                      : nullptr;
                            if (!ncz_cast || !ncz_cast->is_solid_stream) {
                                best_cand->nca = std::make_shared<NCA>(matched_file);
                            }
                        }
                        matched_cand_nca = best_cand->nca;
                    }

                    if (!matched_cand_name.empty()) {
                        used_files.insert(matched_cand_name);
                    }

                    // Lazily instantiate NCA only for the selected matched file
                    if (matched_file != nullptr && matched_cand_nca == nullptr) {
                        matched_cand_nca = std::make_shared<NCA>(matched_file);
                    }

                    next_file = matched_file;
                    if (matched_cand_nca != nullptr) {
                        auto next_nca = matched_cand_nca;
                        if (next_nca->GetType() == NCAContentType::Program) {
                            const u64 prog_tid = (next_nca->GetTitleId() != 0)
                                                     ? next_nca->GetTitleId()
                                                     : cnmt.GetTitleID();
                            if (program_status.find(prog_tid) == program_status.end() ||
                                next_nca->GetStatus() == Loader::ResultStatus::Success) {
                                program_status[prog_tid] = next_nca->GetStatus();
                            }
                            if ((prog_tid & 0xFFFULL) == 0) {
                                program_ids.insert(prog_tid);
                                if (is_base_program_record &&
                                    next_nca->GetStatus() == Loader::ResultStatus::Success) {
                                    repacked_base_program_tids.insert(prog_tid);
                                }
                            }
                        }

                        if (next_nca->GetStatus() != Loader::ResultStatus::Success &&
                            next_nca->GetStatus() != Loader::ResultStatus::ErrorMissingBKTRBaseRomFS) {
                            continue;
                        }

                        if ((cnmt.GetTitleID() & 0x800) != 0 ||
                            next_nca->GetStatus() == Loader::ResultStatus::ErrorMissingBKTRBaseRomFS) {
                            if ((next_nca->GetTitleId() & 0x7FF) != 0 &&
                                (next_nca->GetTitleId() & 0x800) == 0) {
                                ncas[next_nca->GetTitleId()][{cnmt.GetType(), rec.type}] =
                                    std::move(next_nca);
                            } else {
                                const u64 update_tid =
                                    ((cnmt.GetTitleID() & 0x800) != 0)
                                        ? cnmt.GetTitleID()
                                        : (FileSys::GetBaseTitleID(
                                               next_nca->GetTitleId() != 0 ? next_nca->GetTitleId()
                                                                           : cnmt.GetTitleID()) |
                                           0x800ULL);
                                auto& target_map = ncas[update_tid];
                                const TitleType eff_type = TitleType::Update;
                                auto existing = target_map.find({eff_type, rec.type});

                                if (existing != target_map.end() && rec.type == ContentRecordType::Program) {
                                    continue;
                                }
                                target_map[{eff_type, rec.type}] = std::move(next_nca);
                            }
                        } else {
                            const u64 target_tid = (next_nca->GetTitleId() != 0)
                                                       ? next_nca->GetTitleId()
                                                       : cnmt.GetTitleID();
                            auto& target_map = ncas[target_tid];
                            auto existing = target_map.find({cnmt.GetType(), rec.type});
                            if (existing != target_map.end() && rec.type == ContentRecordType::Program) {
                                const bool old_ok =
                                    existing->second &&
                                    existing->second->GetStatus() == Loader::ResultStatus::Success;
                                const bool new_ok =
                                    next_nca->GetStatus() == Loader::ResultStatus::Success;
                                if (old_ok && !new_ok) {
                                    continue;
                                }
                            }
                            target_map[{cnmt.GetType(), rec.type}] = std::move(next_nca);
                        }
                        continue;
                    }
                }

                if (next_file == nullptr) {
                    if (rec.type != ContentRecordType::DeltaFragment) {
                        LOG_DEBUG(Service_FS,
                                  "NCA with ID {}.nca is listed in content metadata, but not present in this package.",
                                  id_string);
                    }
                    continue;
                }

                auto next_nca = std::make_shared<NCA>(std::move(next_file));

                if (next_nca->GetType() == NCAContentType::Program) {
                    const u64 prog_tid = (next_nca->GetTitleId() != 0)
                                             ? next_nca->GetTitleId()
                                             : cnmt.GetTitleID();
                    if (program_status.find(prog_tid) == program_status.end() ||
                        next_nca->GetStatus() == Loader::ResultStatus::Success) {
                        program_status[prog_tid] = next_nca->GetStatus();
                    }
                    if ((prog_tid & 0xFFFULL) == 0) {
                        program_ids.insert(prog_tid);
                    }
                }

                if (next_nca->GetStatus() != Loader::ResultStatus::Success &&
                    next_nca->GetStatus() != Loader::ResultStatus::ErrorMissingBKTRBaseRomFS) {
                    continue;
                }

                // If the last 3 hexadecimal digits of the CNMT TitleID is 0x800 or is missing the
                // BKTRBaseRomFS, this is an update NCA. Otherwise, this is a base or DLC NCA.
                if ((cnmt.GetTitleID() & 0x800) != 0 ||
                    next_nca->GetStatus() == Loader::ResultStatus::ErrorMissingBKTRBaseRomFS) {
                    if ((next_nca->GetTitleId() & 0x7FF) != 0 &&
                        (next_nca->GetTitleId() & 0x800) == 0) {
                        ncas[next_nca->GetTitleId()][{cnmt.GetType(), rec.type}] =
                            std::move(next_nca);
                    } else {
                        const u64 update_tid =
                            ((cnmt.GetTitleID() & 0x800) != 0)
                                ? cnmt.GetTitleID()
                                : (FileSys::GetBaseTitleID(
                                       next_nca->GetTitleId() != 0 ? next_nca->GetTitleId()
                                                                   : cnmt.GetTitleID()) |
                                   0x800ULL);
                        auto& target_map = ncas[update_tid];
                        const TitleType eff_type = TitleType::Update;
                        auto existing = target_map.find({eff_type, rec.type});

                        if (existing != target_map.end() && rec.type == ContentRecordType::Program) {
                            continue;
                        }
                        target_map[{eff_type, rec.type}] = std::move(next_nca);
                    }
                } else {
                    const u64 target_tid = (next_nca->GetTitleId() != 0)
                                               ? next_nca->GetTitleId()
                                               : cnmt.GetTitleID();
                    auto& target_map = ncas[target_tid];
                    auto existing = target_map.find({cnmt.GetType(), rec.type});

                    if (existing != target_map.end() && rec.type == ContentRecordType::Program) {
                        const bool old_ok =
                            existing->second &&
                            existing->second->GetStatus() == Loader::ResultStatus::Success;
                        const bool new_ok =
                            next_nca->GetStatus() == Loader::ResultStatus::Success;
                        if (old_ok && !new_ok) {
                            continue;
                        }
                    }
                    target_map[{cnmt.GetType(), rec.type}] = std::move(next_nca);
                }
            }
        }
    }

    // If a container's base Application Program NCA was repacked/merged (matched via content fallback
    // rather than exact CNMT hash), any leftover BKTR delta update NCA in the same container cannot
    // be applied on top of the already-modified base RomFS without corrupting it.
    // Fallback header-summary scan for stitched .nsz/.nsp images whose CNMT lacked '.cnmt.' suffix or >10MB.
    if (program_ids.empty() && ncas.empty()) {
        for (const auto& outer_file : files) {
            if (!outer_file) {
                continue;
            }
            std::string nl = outer_file->GetName();
            std::transform(nl.begin(), nl.end(), nl.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (!nl.ends_with(".nca") && !nl.ends_with(".ncz")) {
                continue;
            }
            VirtualFile file_to_use = outer_file;
            if (is_nsz_container || nl.ends_with(".ncz") || IsNczFile(outer_file)) {
                file_to_use = std::make_shared<NCZVirtualFile>(outer_file);
            }
            const auto summary = NCA::PeekHeaderSummary(file_to_use);
            if (!summary.valid || summary.title_id == 0) {
                continue;
            }
            auto nca = std::make_shared<NCA>(file_to_use);
            const u64 tid = nca->GetTitleId() != 0 ? nca->GetTitleId() : summary.title_id;
            const bool is_upd = summary.is_update || ((tid & 0x800ULL) != 0);
            const bool is_dlc = !is_upd && ((tid & 0x7FFULL) != 0);
            const TitleType ttype = is_upd ? TitleType::Update : (is_dlc ? TitleType::AOC : TitleType::Application);
            ContentRecordType rtype = ContentRecordType::Data;
            if (summary.type == NCAContentType::Program) {
                rtype = ContentRecordType::Program;
                program_status[tid] = nca->GetStatus();
                if ((tid & 0xFFFULL) == 0) {
                    program_ids.insert(tid);
                }
            } else if (summary.type == NCAContentType::Control) {
                rtype = ContentRecordType::Control;
            } else if (summary.type == NCAContentType::Meta) {
                rtype = ContentRecordType::Meta;
            } else if (summary.type == NCAContentType::PublicData) {
                rtype = ContentRecordType::Data;
            }
            if (nca->GetStatus() == Loader::ResultStatus::Success ||
                nca->GetStatus() == Loader::ResultStatus::ErrorMissingBKTRBaseRomFS) {
                ncas[tid][{ttype, rtype}] = std::move(nca);
            }
        }
    }

    for (const u64 base_tid : repacked_base_program_tids) {
        program_status[base_tid] = Loader::ResultStatus::Success;
    }
}
} // namespace FileSys
