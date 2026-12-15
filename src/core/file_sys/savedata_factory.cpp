// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2018 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstring>
#include <unordered_set>

#include "common/assert.h"
#include "common/common_types.h"
#include "common/hex_util.h"
#include "common/logging.h"
#include "common/swap.h"
#include "common/uuid.h"
#include "core/core.h"
#include "core/file_sys/common_funcs.h"
#include "core/file_sys/savedata_factory.h"
#include "core/file_sys/vfs/vfs.h"
#include "core/hle/service/acc/profile_manager.h"

namespace FileSys {

namespace {

bool ShouldSaveDataBeAutomaticallyCreated(SaveDataSpaceId space, const SaveDataAttribute& attr) {
    return attr.type == SaveDataType::Cache || attr.type == SaveDataType::Temporary ||
           (space == SaveDataSpaceId::User && ///< Normal Save Data -- Current Title & User
            (attr.type == SaveDataType::Account || attr.type == SaveDataType::Device) &&
            attr.system_save_data_id == 0);
}

std::string GetFutureSpaceRelativePath(SaveDataSpaceId space_id, SaveDataType type, u64 title_id,
                                       u128 user_id) {
    // Only detect nand user saves.
    if (space_id != SaveDataSpaceId::User) {
        return "";
    }

    Common::UUID uuid;
    std::memcpy(uuid.uuid.data(), user_id.data(), sizeof(Common::UUID));

    // Only detect account/device saves from the future location.
    switch (type) {
    case SaveDataType::Account:
        return fmt::format("save/account/{}/{:016X}/0", uuid.RawString(), title_id);
    case SaveDataType::Device:
        return fmt::format("save/device/{:016X}/0", title_id);
    default:
        return "";
    }
}

bool IsHexString(std::string_view s, std::size_t expected_len) {
    if (s.size() != expected_len) {
        return false;
    }
    return std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isxdigit(c) != 0; });
}

u64 ParseHexU64(std::string_view str) {
    if (!IsHexString(str, 16)) {
        return 0;
    }
    const auto bytes = Common::HexStringToArray<0x8>(str);
    u64 out{};
    std::memcpy(&out, bytes.data(), sizeof(u64));
    return Common::swap64(out);
}

u128 ParseUserIdHex(std::string_view str) {
    u128 out{};
    if (!IsHexString(str, 32)) {
        return out;
    }
    out[1] = ParseHexU64(str.substr(0, 16));
    out[0] = ParseHexU64(str.substr(16, 16));
    return out;
}

std::pair<VirtualDir, std::string> GetExtraDataSidecarLocation(const VirtualDir& save_dir) {
    if (save_dir == nullptr) {
        return {nullptr, ""};
    }
    auto parent = save_dir->GetParentDirectory();
    const auto name = save_dir->GetName();
    if (parent != nullptr && !name.empty()) {
        return {std::move(parent), fmt::format("{}{}", name, GetSaveDataExtraDataFileName())};
    }
    return {save_dir, GetSaveDataExtraDataFileName()};
}

constexpr s64 DefaultExtraDataAvailableSize = 0x4000000;
constexpr s64 DefaultExtraDataJournalSize = 0x100000;

} // Anonymous namespace

SaveDataFactory::SaveDataFactory(Core::System& system_, ProgramId program_id_,
                                 VirtualDir save_directory_)
    : system{system_}, program_id{program_id_}, dir{std::move(save_directory_)} {}

SaveDataFactory::~SaveDataFactory() = default;

VirtualDir SaveDataFactory::Create(SaveDataSpaceId space, const SaveDataAttribute& meta) const {
    const auto save_directory = GetFullPath(program_id, dir, space, meta.type, meta.program_id,
                                            meta.user_id, meta.system_save_data_id);
    if (save_directory.empty()) {
        return nullptr;
    }

    return dir->CreateDirectoryRelative(save_directory);
}

VirtualDir SaveDataFactory::Open(SaveDataSpaceId space, const SaveDataAttribute& meta) const {
    if (dir == nullptr) {
        return nullptr;
    }
    const auto save_directory = GetFullPath(program_id, dir, space, meta.type, meta.program_id,
                                            meta.user_id, meta.system_save_data_id);
    if (save_directory.empty()) {
        return nullptr;
    }

    auto HasContent = [](const VirtualDir& d) -> bool {
        if (d == nullptr) {
            return false;
        }
        if (!d->GetSubdirectories().empty()) {
            return true;
        }
        for (const auto& f : d->GetFiles()) {
            const auto name = f->GetName();
            if (name != GetSaveDataSizeFileName() && name != GetSaveDataExtraDataFileName()) {
                return true;
            }
        }
        return false;
    };

    auto out = dir->GetDirectoryRelative(save_directory);
    if (HasContent(out)) {
        return out;
    }

    // 1. If not found or empty, try with normalized base title ID
    const u64 raw_tid = meta.program_id != 0 ? meta.program_id : program_id;
    const u64 base_tid = FileSys::GetBaseTitleID(raw_tid);
    if (base_tid != 0 && base_tid != raw_tid) {
        const auto base_save_directory = GetFullPath(base_tid, dir, space, meta.type, base_tid,
                                                    meta.user_id, meta.system_save_data_id);
        auto base_out = dir->GetDirectoryRelative(base_save_directory);
        if (HasContent(base_out)) {
            LOG_INFO(Service_FS, "Found existing save data using base title ID: {}", base_save_directory);
            return base_out;
        }
    }

    // 2. One-Time Migration: If current user's save is empty, and exactly one orphaned UUID folder (not an existing profile in ProfileManager) has data for this TID, copy it into the current user's folder once
    if (space == SaveDataSpaceId::User && (meta.type == SaveDataType::Account || meta.type == SaveDataType::Device)) {
        const std::string space_path = GetSaveDataSpaceIdPath(space);
        const std::string user_save_root = fmt::format("{}save/{:016X}", space_path, 0);
        if (const auto root_dir = dir->GetDirectoryRelative(user_save_root); root_dir != nullptr) {
            std::vector<std::pair<VirtualDir, std::string>> orphaned_candidates;
            const auto& profile_manager = system.GetProfileManager();
            const std::string cur_user_str = fmt::format("{:016X}{:016X}", meta.user_id[1], meta.user_id[0]);

            for (const auto& user_sub : root_dir->GetSubdirectories()) {
                if (user_sub == nullptr) {
                    continue;
                }
                const std::string sub_name = user_sub->GetName();
                if (sub_name == cur_user_str) {
                    continue;
                }
                const Common::UUID cand_uuid(sub_name);
                if (cand_uuid.IsValid() && profile_manager.UserExists(cand_uuid)) {
                    // Belongs to an existing active profile -- never read/write or migrate another active profile's folder
                    continue;
                }

                for (u64 cand_id : {raw_tid, base_tid}) {
                    if (cand_id == 0) continue;
                    const std::string cand_name = fmt::format("{:016X}", cand_id);
                    if (const auto cand_dir = user_sub->GetSubdirectory(cand_name); HasContent(cand_dir)) {
                        orphaned_candidates.emplace_back(cand_dir, sub_name);
                        break;
                    }
                }
            }

            if (orphaned_candidates.size() == 1) {
                const auto& [src_cand_dir, orphan_uuid_str] = orphaned_candidates.front();
                LOG_INFO(Service_FS, "Performing one-time migration of orphaned save data from {} to current user {} for title {:016X}",
                         orphan_uuid_str, cur_user_str, raw_tid);
                if (out == nullptr) {
                    out = Create(space, meta);
                }
                if (out != nullptr) {
                    if (VfsRawCopyD(src_cand_dir, out)) {
                        LOG_INFO(Service_FS, "Successfully migrated orphaned save data into current user's directory for title {:016X}", raw_tid);
                        return out;
                    } else {
                        LOG_ERROR(Service_FS, "Failed to copy orphaned save data during migration for title {:016X}", raw_tid);
                    }
                }
            }
        }
    }

    if (out == nullptr && (ShouldSaveDataBeAutomaticallyCreated(space, meta) && auto_create)) {
        return Create(space, meta);
    }

    return out;
}

VirtualDir SaveDataFactory::GetSaveDataSpaceDirectory(SaveDataSpaceId space) const {
    const auto path = GetSaveDataSpaceIdPath(space);
    if (path.empty()) {
        return nullptr;
    }
    auto space_dir = dir->GetDirectoryRelative(path);
    if (space_dir == nullptr) {
        space_dir = dir->CreateDirectoryRelative(path);
    }
    return space_dir;
}

std::string SaveDataFactory::GetSaveDataSpaceIdPath(SaveDataSpaceId space) {
    switch (space) {
    case SaveDataSpaceId::System:
        return "/system/";
    case SaveDataSpaceId::User:
    case SaveDataSpaceId::SdUser:
        return "/user/";
    case SaveDataSpaceId::SdSystem:
        return "/sd_system/";
    case SaveDataSpaceId::Temporary:
        return "/temp/";
    case SaveDataSpaceId::ProperSystem:
        return "/proper_system/";
    case SaveDataSpaceId::SafeMode:
        return "/safe_mode/";
    default:
        LOG_WARNING(Service_FS, "Unrecognized SaveDataSpaceId: {:02X}", static_cast<u8>(space));
        return "";
    }
}

std::string SaveDataFactory::GetSpaceRelativePath(ProgramId program_id, const VirtualDir& space_dir,
                                                  SaveDataSpaceId space, SaveDataType type,
                                                  u64 title_id, u128 user_id, u64 save_id) {
    // According to switchbrew, if a save is of type SaveData and the title id field is 0, it should
    // be interpreted as the title id of the current process.
    if (type == SaveDataType::Account || type == SaveDataType::Device) {
        if (title_id == 0) {
            title_id = program_id;
        }
    }

    // For compat with a future impl.
    if (std::string future_rel =
            GetFutureSpaceRelativePath(space, type, title_id & ~(0xFFULL), user_id);
        !future_rel.empty() && space_dir != nullptr) {
        if (const auto future_dir = space_dir->GetDirectoryRelative(future_rel);
            future_dir != nullptr) {
            LOG_INFO(Service_FS, "Using save at new location: {}", future_rel);
            return future_rel;
        }
    }

    switch (type) {
    case SaveDataType::System:
        return fmt::format("save/{:016X}/{:016X}{:016X}", save_id, user_id[1], user_id[0]);
    case SaveDataType::Account:
    case SaveDataType::Device:
        return fmt::format("save/{:016X}/{:016X}{:016X}/{:016X}", 0, user_id[1], user_id[0],
                           title_id);
    case SaveDataType::Bcat:
        return fmt::format("save/bcat/{:016X}", title_id);
    case SaveDataType::Temporary:
        return fmt::format("{:016X}/{:016X}{:016X}/{:016X}", 0, user_id[1], user_id[0], title_id);
    case SaveDataType::Cache:
        return fmt::format("save/cache/{:016X}", title_id);
    case SaveDataType::SystemBcat:
        return fmt::format("save/system_bcat/{:016X}", save_id);
    default:
        LOG_WARNING(Service_FS, "Unrecognized SaveDataType: {:02X}", static_cast<u8>(type));
        return "";
    }
}

std::string SaveDataFactory::GetFullPath(ProgramId program_id, VirtualDir dir,
                                         SaveDataSpaceId space, SaveDataType type, u64 title_id,
                                         u128 user_id, u64 save_id) {
    const std::string space_path = GetSaveDataSpaceIdPath(space);
    if (space_path.empty()) {
        return "";
    }
    const auto space_dir = dir != nullptr ? dir->GetDirectoryRelative(space_path) : nullptr;
    const std::string rel_path =
        GetSpaceRelativePath(program_id, space_dir, space, type, title_id, user_id, save_id);
    if (rel_path.empty()) {
        return "";
    }
    return space_path + rel_path;
}

std::string SaveDataFactory::GetUserGameSaveDataRoot(u128 user_id, bool future) {
    if (future) {
        Common::UUID uuid;
        std::memcpy(uuid.uuid.data(), user_id.data(), sizeof(Common::UUID));
        return fmt::format("/user/save/account/{}", uuid.RawString());
    }
    return fmt::format("/user/save/{:016X}/{:016X}{:016X}", 0, user_id[1], user_id[0]);
}

SaveDataSize SaveDataFactory::ReadSaveDataSize(SaveDataType type, u64 title_id,
                                               u128 user_id) const {
    const auto path =
        GetFullPath(program_id, dir, SaveDataSpaceId::User, type, title_id, user_id, 0);
    const auto relative_dir = GetOrCreateDirectoryRelative(dir, path);

    const auto size_file = relative_dir->GetFile(GetSaveDataSizeFileName());
    if (size_file == nullptr || size_file->GetSize() < sizeof(SaveDataSize)) {
        return {0, 0};
    }

    SaveDataSize out;
    if (size_file->ReadObject(&out) != sizeof(SaveDataSize)) {
        return {0, 0};
    }

    return out;
}

void SaveDataFactory::WriteSaveDataSize(SaveDataType type, u64 title_id, u128 user_id,
                                        SaveDataSize new_value) const {
    const auto path =
        GetFullPath(program_id, dir, SaveDataSpaceId::User, type, title_id, user_id, 0);
    const auto relative_dir = GetOrCreateDirectoryRelative(dir, path);

    const auto size_file = relative_dir->CreateFile(GetSaveDataSizeFileName());
    if (size_file == nullptr) {
        return;
    }

    size_file->Resize(sizeof(SaveDataSize));
    size_file->WriteObject(new_value);
}

void SaveDataFactory::SetAutoCreate(bool state) {
    auto_create = state;
}

std::optional<SaveDataExtraData> SaveDataFactory::ReadExtraDataFromDir(const VirtualDir& save_dir) {
    if (save_dir == nullptr) {
        return std::nullopt;
    }

    VirtualFile sidecar{};
    const auto [parent_dir, sidecar_name] = GetExtraDataSidecarLocation(save_dir);
    if (parent_dir != nullptr && !sidecar_name.empty()) {
        sidecar = parent_dir->GetFile(sidecar_name);
    }
    if (sidecar == nullptr) {
        sidecar = save_dir->GetFile(GetSaveDataExtraDataFileName());
    }
    if (sidecar == nullptr || sidecar->GetSize() < sizeof(SaveDataExtraData)) {
        return std::nullopt;
    }

    SaveDataExtraData out{};
    if (sidecar->ReadObject(&out) != sizeof(SaveDataExtraData)) {
        return std::nullopt;
    }
    return out;
}

bool SaveDataFactory::WriteExtraDataToDir(const VirtualDir& save_dir,
                                          const SaveDataExtraData& extra) {
    if (save_dir == nullptr) {
        return false;
    }
    const auto [parent_dir, sidecar_name] = GetExtraDataSidecarLocation(save_dir);
    if (parent_dir == nullptr || sidecar_name.empty()) {
        return false;
    }

    auto sidecar = parent_dir->CreateFile(sidecar_name);
    if (sidecar == nullptr) {
        sidecar = save_dir->CreateFile(GetSaveDataExtraDataFileName());
    }
    if (sidecar == nullptr) {
        return false;
    }

    sidecar->Resize(sizeof(SaveDataExtraData));
    return sidecar->WriteObject(extra) == sizeof(SaveDataExtraData);
}

SaveDataExtraData SaveDataFactory::MakeDefaultExtraData(const VirtualDir& save_dir,
                                                        const SaveDataAttribute& attr, u64 owner_id,
                                                        s64 available_size, s64 journal_size,
                                                        u32 flags) {
    SaveDataExtraData extra{};
    extra.attr = attr;
    extra.owner_id =
        owner_id != 0 ? owner_id : (attr.program_id != 0 ? attr.program_id : attr.system_save_data_id);
    extra.timestamp =
        std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch())
            .count();
    extra.flags = flags;
    extra.commit_id = 1;

    if (save_dir != nullptr && (available_size <= 0 || journal_size <= 0)) {
        if (const auto size_file = save_dir->GetFile(GetSaveDataSizeFileName());
            size_file != nullptr && size_file->GetSize() >= sizeof(SaveDataSize)) {
            SaveDataSize sz{};
            if (size_file->ReadObject(&sz) == sizeof(SaveDataSize)) {
                if (available_size <= 0 && sz.normal > 0) {
                    available_size = static_cast<s64>(sz.normal);
                }
                if (journal_size <= 0 && sz.journal > 0) {
                    journal_size = static_cast<s64>(sz.journal);
                }
            }
        }
    }

    const s64 dir_size = save_dir != nullptr ? static_cast<s64>(save_dir->GetSize()) : 0;
    extra.available_size =
        available_size > 0 ? available_size : (std::max)(DefaultExtraDataAvailableSize, dir_size);
    extra.journal_size = journal_size > 0 ? journal_size : DefaultExtraDataJournalSize;
    return extra;
}

u64 SaveDataFactory::ComputeSaveDataId(SaveDataSpaceId space, const SaveDataAttribute& attr) {
    if (attr.system_save_data_id != 0) {
        return attr.system_save_data_id;
    }

    // 64-bit FNV-1a over space and save attribute fields for deterministic unique SaveDataId.
    u64 hash = 0xCBF29CE484222325ULL;
    const auto mix_bytes = [&hash](const void* ptr, std::size_t len) {
        const auto* bytes = static_cast<const u8*>(ptr);
        for (std::size_t i = 0; i < len; ++i) {
            hash ^= bytes[i];
            hash *= 0x100000001B3ULL;
        }
    };
    mix_bytes(&space, sizeof(space));
    mix_bytes(&attr.program_id, sizeof(attr.program_id));
    mix_bytes(&attr.user_id, sizeof(attr.user_id));
    mix_bytes(&attr.system_save_data_id, sizeof(attr.system_save_data_id));
    mix_bytes(&attr.type, sizeof(attr.type));
    mix_bytes(&attr.rank, sizeof(attr.rank));
    mix_bytes(&attr.index, sizeof(attr.index));
    return hash == 0 ? 1ULL : hash;
}

std::vector<SaveDataFactory::SaveDataEntry> SaveDataFactory::EnumerateSaveData(
    SaveDataSpaceId space, const VirtualDir& space_dir) {
    std::vector<SaveDataEntry> entries;
    if (space_dir == nullptr) {
        return entries;
    }

    std::unordered_set<std::string> seen_paths;
    const auto add_entry = [&](const VirtualDir& entry_dir, SaveDataAttribute attr) {
        if (entry_dir == nullptr) {
            return;
        }
        const std::string full_path = entry_dir->GetFullPath();
        if (!full_path.empty() && !seen_paths.insert(full_path).second) {
            return;
        }

        u64 image_size = entry_dir->GetSize();
        if (const auto extra = ReadExtraDataFromDir(entry_dir); extra.has_value()) {
            if (extra->attr.type == attr.type || attr.program_id == 0) {
                attr = extra->attr;
            }
            if (extra->available_size > 0) {
                image_size = static_cast<u64>(extra->available_size);
            }
        }
        entries.push_back(SaveDataEntry{
            .space = space,
            .attribute = attr,
            .save_data_id = ComputeSaveDataId(space, attr),
            .save_image_size = image_size,
            .dir = entry_dir,
        });
    };

    if (space == SaveDataSpaceId::Temporary) {
        for (const auto& save_id_dir : space_dir->GetSubdirectories()) {
            if (!IsHexString(save_id_dir->GetName(), 16)) {
                continue;
            }
            const u64 save_id = ParseHexU64(save_id_dir->GetName());
            for (const auto& user_dir : save_id_dir->GetSubdirectories()) {
                if (!IsHexString(user_dir->GetName(), 32)) {
                    continue;
                }
                const u128 user_id = ParseUserIdHex(user_dir->GetName());
                for (const auto& title_dir : user_dir->GetSubdirectories()) {
                    if (!IsHexString(title_dir->GetName(), 16)) {
                        continue;
                    }
                    if (!title_dir->GetFiles().empty() || !title_dir->GetSubdirectories().empty() ||
                        ReadExtraDataFromDir(title_dir).has_value()) {
                        add_entry(title_dir, SaveDataAttribute::Make(
                                                 ParseHexU64(title_dir->GetName()),
                                                 SaveDataType::Temporary, user_id, save_id));
                    }
                }
            }
        }
        return entries;
    }

    const auto save_root = space_dir->GetSubdirectory("save");
    if (save_root == nullptr) {
        return entries;
    }

    for (const auto& sub : save_root->GetSubdirectories()) {
        const auto name = sub->GetName();
        if (name == "cache") {
            for (const auto& title_dir : sub->GetSubdirectories()) {
                if (IsHexString(title_dir->GetName(), 16)) {
                    add_entry(title_dir, SaveDataAttribute::Make(ParseHexU64(title_dir->GetName()),
                                                                 SaveDataType::Cache, InvalidUserId,
                                                                 0));
                }
            }
        } else if (name == "bcat") {
            for (const auto& title_dir : sub->GetSubdirectories()) {
                if (IsHexString(title_dir->GetName(), 16)) {
                    add_entry(title_dir, SaveDataAttribute::Make(ParseHexU64(title_dir->GetName()),
                                                                 SaveDataType::Bcat, InvalidUserId,
                                                                 0));
                }
            }
        } else if (name == "system_bcat") {
            for (const auto& sid_dir : sub->GetSubdirectories()) {
                if (IsHexString(sid_dir->GetName(), 16)) {
                    add_entry(sid_dir, SaveDataAttribute::Make(0, SaveDataType::SystemBcat,
                                                               InvalidUserId,
                                                               ParseHexU64(sid_dir->GetName())));
                }
            }
        } else if (name == "account") {
            for (const auto& uuid_dir : sub->GetSubdirectories()) {
                const Common::UUID uuid{uuid_dir->GetName()};
                if (!uuid.IsValid()) {
                    continue;
                }
                u128 user_id{};
                std::memcpy(user_id.data(), uuid.uuid.data(), sizeof(Common::UUID));
                for (const auto& title_dir : uuid_dir->GetSubdirectories()) {
                    if (!IsHexString(title_dir->GetName(), 16)) {
                        continue;
                    }
                    if (const auto slot0 = title_dir->GetSubdirectory("0"); slot0 != nullptr) {
                        add_entry(slot0, SaveDataAttribute::Make(ParseHexU64(title_dir->GetName()),
                                                                 SaveDataType::Account, user_id,
                                                                 0));
                    }
                }
            }
        } else if (name == "device") {
            for (const auto& title_dir : sub->GetSubdirectories()) {
                if (!IsHexString(title_dir->GetName(), 16)) {
                    continue;
                }
                if (const auto slot0 = title_dir->GetSubdirectory("0"); slot0 != nullptr) {
                    add_entry(slot0, SaveDataAttribute::Make(ParseHexU64(title_dir->GetName()),
                                                             SaveDataType::Device, InvalidUserId,
                                                             0));
                }
            }
        } else if (IsHexString(name, 16)) {
            const u64 save_id = ParseHexU64(name);
            for (const auto& user_dir : sub->GetSubdirectories()) {
                if (!IsHexString(user_dir->GetName(), 32)) {
                    continue;
                }
                const u128 user_id = ParseUserIdHex(user_dir->GetName());
                if (save_id != 0) {
                    add_entry(user_dir,
                              SaveDataAttribute::Make(0, SaveDataType::System, user_id, save_id));
                    continue;
                }
                for (const auto& title_dir : user_dir->GetSubdirectories()) {
                    if (!IsHexString(title_dir->GetName(), 16)) {
                        continue;
                    }
                    const auto type = (user_id == InvalidUserId) ? SaveDataType::Device
                                                                 : SaveDataType::Account;
                    add_entry(title_dir, SaveDataAttribute::Make(ParseHexU64(title_dir->GetName()),
                                                                 type, user_id, 0));
                }
            }
        }
    }

    return entries;
}

} // namespace FileSys
