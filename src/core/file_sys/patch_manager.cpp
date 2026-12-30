// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2018 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <set>
#include <sstream>
#include <stdexcept>
#include <unordered_set>
#include <fstream>
#include <filesystem>
#include <iterator>

#include "common/compat_registry.h"
#include "common/fs/file.h"
#include "common/fs/fs.h"
#include "common/fs/fs_paths.h"
#include "common/fs/path_util.h"
#include "common/hex_util.h"
#include "common/logging.h"
#include "common/settings.h"
#include "common/string_util.h"
#include <fmt/format.h>
#include <nlohmann/json.hpp>

#include "core/core.h"
#include "core/file_sys/common_funcs.h"
#include "core/file_sys/content_archive.h"
#include "core/file_sys/control_metadata.h"
#include "core/file_sys/fsmitm_romfsbuild.h"
#include "core/file_sys/ips_layer.h"
#include "core/file_sys/patch_manager.h"
#include "core/file_sys/registered_cache.h"
#include "core/file_sys/romfs.h"
#include "core/file_sys/vfs/vfs_cached.h"
#include "core/file_sys/vfs/vfs_layered.h"
#include "core/file_sys/vfs/vfs_vector.h"
#include "core/frontend/framebuffer_layout.h"
#include "core/hle/service/filesystem/filesystem.h"
#include "core/hle/service/ns/language.h"
#include "core/hle/service/set/settings_server.h"
#include "core/loader/loader.h"
#include "core/loader/nso.h"
#include "core/memory/cheat_parser.h"

namespace FileSys {
namespace {

struct ParsedControlCacheKey {
    u64 title_id = 0;
    u64 nca_size = 0;
    u64 header_hash = 0;
    std::string nca_name;

    bool operator==(const ParsedControlCacheKey&) const = default;
};

struct ParsedControlCacheKeyHash {
    size_t operator()(const ParsedControlCacheKey& key) const noexcept {
        u64 h = 14695981039346656037ULL;
        const auto mix = [&](u64 v) {
            h ^= v;
            h *= 1099511628211ULL;
        };
        mix(key.title_id);
        mix(key.nca_size);
        mix(key.header_hash);
        mix(std::hash<std::string>{}(key.nca_name));
        return static_cast<size_t>(h);
    }
};

ParsedControlCacheKey MakeParsedControlCacheKey(const NCA& nca) {
    ParsedControlCacheKey key{
        .title_id = nca.GetTitleId(),
        .nca_name = nca.GetName(),
    };
    const auto base = nca.GetBaseFile() != nullptr ? nca.GetBaseFile() : nca.GetRomFS();
    if (base != nullptr) {
        key.nca_size = static_cast<u64>(base->GetSize());
        std::array<u8, 4096> hdr{};
        const size_t bytes_read = base->Read(hdr.data(), hdr.size(), 0);
        u64 fnv = 14695981039346656037ULL;
        for (size_t i = 0; i < bytes_read; ++i) {
            fnv ^= hdr[i];
            fnv *= 1099511628211ULL;
        }
        key.header_hash = fnv;
    }
    return key;
}

struct CachedParsedControl {
    std::vector<u8> nacp_bytes;
    std::string nacp_name;
    VirtualFile icon_file;
};
std::mutex s_parsed_control_mutex;
std::unordered_map<ParsedControlCacheKey, CachedParsedControl, ParsedControlCacheKeyHash>
    s_parsed_control_cache;

std::mutex s_main_build_id_mutex;
std::unordered_map<u64, std::string> s_loaded_main_build_ids;
std::unordered_map<u64, std::unordered_set<std::string>> s_skipped_mismatched_program_mods;
std::unordered_map<u64, std::vector<VirtualFile>> s_embedded_exefs_patches;

std::vector<VirtualFile> CollectEmbeddedExeFSPatches(u64 title_id, const std::string& build_id) {
    const u64 base_tid = title_id & ~0x1FFFULL;
    std::vector<VirtualFile> candidates;
    {
        std::scoped_lock lock{s_main_build_id_mutex};
        if (const auto it = s_embedded_exefs_patches.find(base_tid);
            it != s_embedded_exefs_patches.end()) {
            candidates = it->second;
        }
    }
    if (candidates.empty()) {
        return {};
    }
    const auto nso_build_id = fmt::format("{:0<64}", build_id);
    std::vector<VirtualFile> matched;
    for (const auto& file : candidates) {
        if (!file) {
            continue;
        }
        const auto ext = Common::ToLower(file->GetExtension());
        if (ext == "ips") {
            const auto name = file->GetName();
            const auto this_build_id = fmt::format("{:0<64}", name.substr(0, name.find('.')));
            if (Common::ToUpper(nso_build_id) == Common::ToUpper(this_build_id)) {
                matched.push_back(file);
            }
        } else if (ext == "pchtxt") {
            IPSwitchCompiler compiler{file};
            if (!compiler.IsValid()) {
                continue;
            }
            const auto this_build_id = Common::HexToString(compiler.GetBuildID());
            if (Common::ToUpper(nso_build_id) == Common::ToUpper(this_build_id)) {
                matched.push_back(file);
            }
        }
    }
    return matched;
}

constexpr u32 SINGLE_BYTE_MODULUS = 0x100;


constexpr std::array<const char*, 14> EXEFS_FILE_NAMES{
    "main",    "main.npdm", "rtld",    "sdk",     "subsdk0", "subsdk1", "subsdk2",
    "subsdk3", "subsdk4",   "subsdk5", "subsdk6", "subsdk7", "subsdk8", "subsdk9",
};

enum class TitleVersionFormat : u8 {
    ThreeElements, ///< vX.Y.Z
    FourElements,  ///< vX.Y.Z.W
};

std::string FormatTitleVersion(u32 version,
                               TitleVersionFormat format = TitleVersionFormat::ThreeElements) {
    std::array<u8, sizeof(u32)> bytes{};
    bytes[0] = static_cast<u8>(version % SINGLE_BYTE_MODULUS);
    for (std::size_t i = 1; i < bytes.size(); ++i) {
        version /= SINGLE_BYTE_MODULUS;
        bytes[i] = static_cast<u8>(version % SINGLE_BYTE_MODULUS);
    }

    if (format == TitleVersionFormat::FourElements) {
        return fmt::format("{}.{}.{}.{}", bytes[3], bytes[2], bytes[1], bytes[0]);
    }
    return fmt::format("{}.{}.{}", bytes[3], bytes[2], bytes[1]);
}

// Returns a directory with name matching name case-insensitive. Returns nullptr if directory
// doesn't have a directory with name.
VirtualDir FindSubdirectoryCaseless(const VirtualDir dir, std::string_view name) {
#ifdef _WIN32
    return dir->GetSubdirectory(name);
#else
    const auto subdirs = dir->GetSubdirectories();
    for (const auto& subdir : subdirs) {
        std::string dir_name = Common::ToLower(subdir->GetName());
        if (dir_name == name) {
            return subdir;
        }
    }

    return nullptr;
#endif
}

[[maybe_unused]] static std::unordered_map<std::string, bool> ReadCheatToggles(const std::filesystem::path& path) {
    std::unordered_map<std::string, bool> toggles;
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) {
        return toggles;
    }
    std::ifstream file(path);
    if (!file.is_open()) {
        return toggles;
    }
    std::string line;
    std::string current_cheat_name;
    while (std::getline(file, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) {
            line.pop_back();
        }
        if (line.empty()) continue;
        if (line.front() == '[' && line.back() == ']') {
            std::string tag = line.substr(1, line.size() - 2);
            std::string tag_lower = Common::ToLower(tag);
            if (tag_lower == "enabled" || tag_lower == "on" || tag_lower == "true" || tag_lower == "1") {
                if (!current_cheat_name.empty()) {
                    toggles[current_cheat_name] = true;
                }
            } else if (tag_lower == "disabled" || tag_lower == "off" || tag_lower == "false" || tag_lower == "0") {
                if (!current_cheat_name.empty()) {
                    toggles[current_cheat_name] = false;
                }
            } else {
                current_cheat_name = tag;
            }
        }
    }
    return toggles;
}

std::optional<Core::Memory::CheatList> ReadCheatFileFromFolder(
    u64 title_id, const PatchManager::BuildID& build_id_, const VirtualDir& base_path, bool upper) {
    const auto build_id_raw = Common::HexToString(build_id_, true);
    const auto build_id = build_id_raw.substr(0, sizeof(u64) * 2);
    const auto expected_name = fmt::format("{}.txt", build_id);

    // Case-insensitive file lookup across directory entries so lowercase <build_id>.txt works on Android Linux
    VirtualFile file = base_path->GetFile(expected_name);
    if (file == nullptr) {
        const auto expected_upper = Common::ToUpper(expected_name);
        for (const auto& entry : base_path->GetFiles()) {
            if (Common::ToUpper(entry->GetName()) == expected_upper) {
                file = entry;
                break;
            }
        }
    }

    if (file == nullptr) {
        LOG_INFO(Common_Filesystem, "No cheats file found for title_id={:016X}, build_id={}",
                 title_id, build_id);
        return std::nullopt;
    }

    std::vector<u8> data(file->GetSize());
    if (file->Read(data.data(), data.size()) != data.size()) {
        LOG_INFO(Common_Filesystem, "Failed to read cheats file for title_id={:016X}, build_id={}",
                 title_id, build_id);
        return std::nullopt;
    }

    const Core::Memory::TextCheatParser parser{Settings::values.enable_cheats_by_default.GetValue()};
    return parser.Parse(std::string_view(reinterpret_cast<const char*>(data.data()), data.size()));
}

void AppendCommaIfNotEmpty(std::string& to, std::string_view with) {
    if (to.empty()) {
        to += with;
    } else {
        to += ", ";
        to += with;
    }
}

bool HasAnyFilesRecursive(const VirtualDir& dir) {
    if (dir == nullptr) {
        return false;
    }
    if (!dir->GetFiles().empty()) {
        return true;
    }
    for (const auto& subdir : dir->GetSubdirectories()) {
        if (HasAnyFilesRecursive(subdir)) {
            return true;
        }
    }
    return false;
}

bool IsDirValidAndNonEmpty(const VirtualDir& dir) {
    return HasAnyFilesRecursive(dir);
}

bool IsVersionedExternalUpdateDisabled(const std::vector<std::string>& disabled, u32 version) {
    const std::string disabled_key = fmt::format("Update@{}", version);
    return std::find(disabled.cbegin(), disabled.cend(), disabled_key) != disabled.cend() ||
           std::find(disabled.cbegin(), disabled.cend(), "Update") != disabled.cend();
}

std::string GetUpdateVersionStringFromSlot(const ContentProvider* provider, u64 update_tid) {
    if (provider == nullptr) {
        return {};
    }

    auto control_nca = provider->GetEntry(update_tid, ContentRecordType::Control);
    if (control_nca == nullptr ||
        control_nca->GetStatus() != Loader::ResultStatus::Success) {
        return {};
    }

    const auto romfs = control_nca->GetRomFS();
    if (romfs == nullptr) {
        return {};
    }

    const auto extracted = ExtractRomFS(romfs);
    if (extracted == nullptr) {
        return {};
    }

    auto nacp_file = extracted->GetFile("control.nacp");
    if (nacp_file == nullptr) {
        nacp_file = extracted->GetFile("Control.nacp");
    }
    if (nacp_file == nullptr) {
        return {};
    }

    NACP nacp{nacp_file};
    return nacp.GetVersionString();
}
} // Anonymous namespace

PatchManager::PatchManager(u64 title_id_,
                           const Service::FileSystem::FileSystemController& fs_controller_,
                           const ContentProvider& content_provider_)
    : title_id{title_id_}, fs_controller{fs_controller_}, content_provider{content_provider_},
      patch_cache{std::make_shared<PatchCache>()} {}

PatchManager::~PatchManager() = default;

u64 PatchManager::GetTitleID() const {
    return title_id;
}

static void SortPatchDirsByPriority(std::vector<VirtualDir>& patch_dirs, const VirtualDir& load_dir) {
    if (patch_dirs.empty()) return;

    std::vector<std::string> priority_order;
    if (load_dir != nullptr) {
        const auto prio_file = load_dir->GetFile("mod_priorities.json");
        if (prio_file != nullptr) {
            const std::string prio_path =
                !prio_file->GetFullPath().empty() ? prio_file->GetFullPath() : prio_file->GetName();
            std::vector<u8> prio_data(prio_file->GetSize());
            const std::size_t read_bytes = prio_file->Read(prio_data.data(), prio_data.size());
            if (read_bytes == prio_data.size()) {
                try {
                    auto j = nlohmann::json::parse(prio_data.begin(), prio_data.end());
                    if (j.contains("priorities") && j["priorities"].is_array()) {
                        for (const auto& item : j["priorities"]) {
                            if (item.is_string()) {
                                priority_order.push_back(item.get<std::string>());
                            }
                        }
                    }
                } catch (const nlohmann::json::exception& e) {
                    LOG_WARNING(Loader,
                                "Failed to parse mod priorities JSON '{}' ({}); falling back to alphabetical order",
                                prio_path, e.what());
                } catch (const std::exception& e) {
                    LOG_WARNING(Loader,
                                "Unexpected error loading mod priorities '{}' ({}); falling back to alphabetical order",
                                prio_path, e.what());
                }
            } else {
                LOG_WARNING(Loader,
                            "Incomplete read of mod priorities '{}' ({} of {} bytes); falling back to alphabetical order",
                            prio_path, read_bytes, prio_data.size());
            }
        }
    }

    if (priority_order.empty()) {
        std::sort(patch_dirs.begin(), patch_dirs.end(),
                  [](const VirtualDir& l, const VirtualDir& r) {
                      if (!l || !r) return l < r;
                      return l->GetName() < r->GetName();
                  });
        return;
    }

    std::stable_sort(patch_dirs.begin(), patch_dirs.end(),
                     [&priority_order](const VirtualDir& l, const VirtualDir& r) {
                         if (!l || !r) return l < r;
                         const auto l_it = std::find(priority_order.begin(), priority_order.end(), l->GetName());
                         const auto r_it = std::find(priority_order.begin(), priority_order.end(), r->GetName());

                         if (l_it != priority_order.end() && r_it != priority_order.end()) {
                             return (l_it - priority_order.begin()) < (r_it - priority_order.begin());
                         }
                         if (l_it != priority_order.end()) return true;
                         if (r_it != priority_order.end()) return false;
                         return l->GetName() < r->GetName();
                     });
}

VirtualDir PatchManager::PatchExeFS(VirtualDir exefs) const {
    LOG_INFO(Loader, "Patching ExeFS for title_id={:016X}", title_id);

    if (exefs == nullptr)
        return exefs;

    const auto disabled = Settings::GetDisabledAddons(title_id);

    bool update_disabled = true;
    std::optional<u32> enabled_version;
    bool checked_external = false;
    bool checked_manual = false;

    const auto* content_union = content_provider.AsContentProviderUnion();
    u64 update_tid = GetUpdateTitleID(title_id);
    if (const u64 s2_up = GetSwitch2UpgradeTitleID(title_id); s2_up != 0 && !content_provider.HasEntry(update_tid, ContentRecordType::Program) && content_provider.HasEntry(s2_up, ContentRecordType::Program)) {
        update_tid = s2_up;
    }

    if (content_union) {
        // First, check FrontendManual (NSZ/XCI container explicitly booted by the user)
        // so standalone (1G+1U+1M) containers override any library Update/base entries.
        const auto* manual_provider = static_cast<const ManualContentProvider*>(
            content_union->GetSlotProvider(ContentProviderUnionSlot::FrontendManual));
        if (manual_provider) {
            const auto manual_update_versions = manual_provider->ListUpdateVersions(update_tid);

            if (!manual_update_versions.empty()) {
                checked_manual = true;
                for (const auto& update_entry : manual_update_versions) {
                    if (!IsVersionedExternalUpdateDisabled(disabled, update_entry.version)) {
                        update_disabled = false;
                        enabled_version = update_entry.version;
                        break;
                    }
                }
            }
        }

        // Fall back to ExternalContentProvider when the booted container did not register an update
        if (!checked_manual) {
            const auto* external_provider = content_union->GetExternalProvider();
            if (external_provider) {
                const auto update_versions = external_provider->ListUpdateVersions(update_tid);

                if (!update_versions.empty()) {
                    checked_external = true;
                    for (const auto& update_entry : update_versions) {
                        if (!IsVersionedExternalUpdateDisabled(disabled, update_entry.version)) {
                            update_disabled = false;
                            enabled_version = update_entry.version;
                            break;
                        }
                    }
                }
            }
        }
    }

    // check for original NAND style
    // Check NAND if: no external updates exist, OR all external updates are disabled
    if (!checked_external && !checked_manual) {
        // Only enable NAND update if it exists AND is not disabled
        // We need to check if an update actually exists in the content provider
        const bool has_nand_update = content_provider.HasEntry(update_tid, ContentRecordType::Program);

        if (has_nand_update) {
            const bool nand_disabled = std::find(disabled.cbegin(), disabled.cend(), "Update (NAND)") != disabled.cend();
            const bool sdmc_disabled = std::find(disabled.cbegin(), disabled.cend(), "Update (SDMC)") != disabled.cend();
            const bool generic_disabled = std::find(disabled.cbegin(), disabled.cend(), "Update") != disabled.cend();

            if (!nand_disabled && !sdmc_disabled && !generic_disabled) {
                update_disabled = false;
            }
        }
    } else if (update_disabled && content_union) {
        const bool nand_disabled = std::find(disabled.cbegin(), disabled.cend(), "Update (NAND)") != disabled.cend();
        const bool sdmc_disabled = std::find(disabled.cbegin(), disabled.cend(), "Update (SDMC)") != disabled.cend();

        if (!nand_disabled || !sdmc_disabled) {
            const auto nand_sdmc_entries = content_union->ListEntriesFilterOrigin(
                std::nullopt, TitleType::Update, ContentRecordType::Program, update_tid);

            for (const auto& [slot, entry] : nand_sdmc_entries) {
                if (slot == ContentProviderUnionSlot::UserNAND ||
                    slot == ContentProviderUnionSlot::SysNAND) {
                    if (!nand_disabled) {
                        update_disabled = false;
                        break;
                    }
                } else if (slot == ContentProviderUnionSlot::SDMC) {
                    if (!sdmc_disabled) {
                        update_disabled = false;
                        break;
                    }
                }
            }
        }
    }

    // Game Updates
    auto base_nca = content_provider.GetEntry(title_id, ContentRecordType::Program);
    std::unique_ptr<NCA> update = nullptr;

    // If we have a specific enabled version from manual or external provider, prefer FrontendManual first
    if (enabled_version.has_value() && content_union) {
        const auto* manual_provider = static_cast<const ManualContentProvider*>(
            content_union->GetSlotProvider(ContentProviderUnionSlot::FrontendManual));
        if (manual_provider) {
            auto file = manual_provider->GetEntryForVersion(update_tid, ContentRecordType::Program, *enabled_version);
            if (file != nullptr) {
                update = std::make_unique<NCA>(file, base_nca.get());
            }
        }

        if (update == nullptr) {
            const auto* external_provider = content_union->GetExternalProvider();
            if (external_provider) {
                auto file = external_provider->GetEntryForVersion(update_tid, ContentRecordType::Program, *enabled_version);
                if (file != nullptr) {
                    update = std::make_unique<NCA>(file, base_nca.get());
                }
            }
        }
    }

    // Fallback to regular content provider if no external update was loaded
    if (update == nullptr && !update_disabled) {
        auto update_raw = content_provider.GetEntryRaw(update_tid, ContentRecordType::Program);
        if (update_raw != nullptr && base_nca != nullptr) {
            update = std::make_unique<NCA>(update_raw, base_nca.get());
            if (update->GetStatus() != Loader::ResultStatus::Success || update->GetExeFS() == nullptr) {
                update = content_provider.GetEntry(update_tid, ContentRecordType::Program);
            }
        } else {
            update = content_provider.GetEntry(update_tid, ContentRecordType::Program);
        }
    }

    if (!update_disabled && update != nullptr && update->GetExeFS() != nullptr) {
        LOG_INFO(Loader, "    ExeFS: Update ({}) applied successfully",
                 FormatTitleVersion(content_provider.GetEntryVersion(update_tid).value_or(0)));
        exefs = update->GetExeFS();
    }

    if (exefs != nullptr) {
        if (const auto main_nso = exefs->GetFile("main")) {
            Loader::NSOHeader header{};
            if (main_nso->ReadObject(&header) == sizeof(header) &&
                header.magic == Common::MakeMagic('N', 'S', 'O', '0')) {
                const auto build_id_raw = Common::HexToString(header.build_id);
                const auto last_nz = build_id_raw.find_last_not_of('0');
                if (last_nz != std::string::npos) {
                    const auto trimmed = Common::ToUpper(build_id_raw.substr(0, last_nz + 1));
                    std::scoped_lock lock{s_main_build_id_mutex};
                    s_loaded_main_build_ids[title_id] = fmt::format("{:0<64}", trimmed);
                    s_skipped_mismatched_program_mods.erase(title_id & ~0x1FFFULL);
                }
            }
        }
    }

    // LayeredExeFS
    const auto load_dir = fs_controller.GetModificationLoadRoot(title_id);
    const auto sdmc_load_dir = fs_controller.GetSDMCModificationLoadRoot(title_id);
    const bool has_load_mods = load_dir != nullptr && (!load_dir->GetFiles().empty() || !load_dir->GetSubdirectories().empty());
    const bool has_sdmc_mods = sdmc_load_dir != nullptr && (!sdmc_load_dir->GetFiles().empty() || !sdmc_load_dir->GetSubdirectories().empty());
    if (has_load_mods || has_sdmc_mods) {
        std::vector<VirtualDir> patch_dirs;
        if (sdmc_load_dir != nullptr) {
            patch_dirs.push_back(sdmc_load_dir);
        }
        if (load_dir != nullptr) {
            const auto load_patch_dirs = load_dir->GetSubdirectories();
            patch_dirs.insert(patch_dirs.end(), load_patch_dirs.begin(), load_patch_dirs.end());
        }

        SortPatchDirsByPriority(patch_dirs, load_dir);

        std::vector<VirtualDir> layers;
        layers.reserve(patch_dirs.size() + 1);
        for (const auto& subdir : patch_dirs) {
            if (std::find(disabled.begin(), disabled.end(), subdir->GetName()) != disabled.end())
                continue;

            auto exefs_dir = FindSubdirectoryCaseless(subdir, "exefs");
            if (exefs_dir != nullptr) {
                bool has_exefs_replacement = false;
                for (const auto& file : exefs_dir->GetFiles()) {
                    if (std::find(EXEFS_FILE_NAMES.begin(), EXEFS_FILE_NAMES.end(),
                                  file->GetName()) != EXEFS_FILE_NAMES.end()) {
                        has_exefs_replacement = true;
                        break;
                    }
                }
                if (has_exefs_replacement) {
                    layers.push_back(std::move(exefs_dir));
                }
            }
        }
        if (!layers.empty()) {
            layers.push_back(exefs);

            auto layered = LayeredVfsDirectory::MakeLayeredDirectory(std::move(layers));
            if (layered != nullptr) {
                LOG_INFO(Loader, "    ExeFS: LayeredExeFS patches applied successfully");
                exefs = std::move(layered);
            }
        }
    }

    std::vector<VirtualFile> embedded_patches;
    if (exefs != nullptr) {
        for (const auto& file : exefs->GetFiles()) {
            if (!file) {
                continue;
            }
            const auto ext = Common::ToLower(file->GetExtension());
            if (ext == "ips" || ext == "pchtxt") {
                embedded_patches.push_back(file);
            }
        }
    }
    {
        std::scoped_lock lock{s_main_build_id_mutex};
        const u64 base_tid = title_id & ~0x1FFFULL;
        if (embedded_patches.empty()) {
            s_embedded_exefs_patches.erase(base_tid);
        } else {
            LOG_INFO(Loader, "    ExeFS: Found {} embedded NSO patch file(s) for {:016X}",
                     embedded_patches.size(), base_tid);
            s_embedded_exefs_patches[base_tid] = std::move(embedded_patches);
        }
    }

    if (Settings::values.dump_exefs) {
        LOG_INFO(Loader, "Dumping ExeFS for title_id={:016X}", title_id);
        const auto dump_dir = fs_controller.GetModificationDumpRoot(title_id);
        if (dump_dir != nullptr) {
            const auto exefs_dir = GetOrCreateDirectoryRelative(dump_dir, "/exefs");
            VfsRawCopyD(exefs, exefs_dir);
        }
    }

    return exefs;
}

std::vector<VirtualDir> PatchManager::GetPatchDirs() const {
    if (!patch_cache) {
        return {};
    }
    std::scoped_lock lock{patch_cache->mutex};
    if (patch_cache->patch_dirs_cached) {
        return patch_cache->cached_patch_dirs;
    }
    const auto load_dir = fs_controller.GetModificationLoadRoot(title_id);
    const auto sdmc_load_dir = fs_controller.GetSDMCModificationLoadRoot(title_id);
    const bool has_load_mods = load_dir != nullptr && (!load_dir->GetFiles().empty() || !load_dir->GetSubdirectories().empty());
    const bool has_sdmc_mods = sdmc_load_dir != nullptr && (!sdmc_load_dir->GetFiles().empty() || !sdmc_load_dir->GetSubdirectories().empty());
    if (!has_load_mods && !has_sdmc_mods) {
        patch_cache->patch_dirs_cached = true;
        return patch_cache->cached_patch_dirs;
    }
    if (sdmc_load_dir != nullptr) {
        patch_cache->cached_patch_dirs.push_back(sdmc_load_dir);
    }
    if (load_dir != nullptr) {
        const auto load_patch_dirs = load_dir->GetSubdirectories();
        patch_cache->cached_patch_dirs.insert(patch_cache->cached_patch_dirs.end(), load_patch_dirs.begin(), load_patch_dirs.end());
    }
    std::sort(patch_cache->cached_patch_dirs.begin(), patch_cache->cached_patch_dirs.end(),
              [](const VirtualDir& l, const VirtualDir& r) { return l->GetName() < r->GetName(); });
    patch_cache->patch_dirs_cached = true;
    return patch_cache->cached_patch_dirs;
}

std::vector<VirtualFile> PatchManager::CollectPatches(const std::vector<VirtualDir>& patch_dirs,
                                                      const std::string& build_id) const {
    if (patch_dirs.empty()) {
        return {};
    }
    if (patch_cache) {
        std::scoped_lock lock{patch_cache->mutex};
        const auto it = patch_cache->cached_collected_patches.find(build_id);
        if (it != patch_cache->cached_collected_patches.end()) {
            return it->second;
        }
    }

    const auto disabled = Settings::GetDisabledAddons(title_id);
    const auto nso_build_id = fmt::format("{:0<64}", build_id);

    std::vector<VirtualFile> out;
    out.reserve(patch_dirs.size());
    for (const auto& subdir : patch_dirs) {
        if (std::find(disabled.cbegin(), disabled.cend(), subdir->GetName()) != disabled.cend())
            continue;

        auto exefs_dir = FindSubdirectoryCaseless(subdir, "exefs");
        if (exefs_dir != nullptr) {
            for (const auto& file : exefs_dir->GetFiles()) {
                const auto ext = Common::ToLower(file->GetExtension());
                if (ext == "ips") {
                    auto name = file->GetName();

                    const auto this_build_id =
                        fmt::format("{:0<64}", name.substr(0, name.find('.')));
                    if (Common::ToUpper(nso_build_id) == Common::ToUpper(this_build_id))
                        out.push_back(file);
                } else if (ext == "pchtxt") {
                    IPSwitchCompiler compiler{file};
                    if (!compiler.IsValid())
                        continue;

                    const auto this_build_id = Common::HexToString(compiler.GetBuildID());
                    if (Common::ToUpper(nso_build_id) == Common::ToUpper(this_build_id))
                        out.push_back(file);
                }
            }
        }
    }

    if (patch_cache) {
        std::scoped_lock lock{patch_cache->mutex};
        patch_cache->cached_collected_patches.emplace(build_id, out);
    }
    return out;
}

std::vector<u8> PatchManager::PatchNSO(const std::vector<u8>& nso, const std::string& name) const {
    if (nso.size() < sizeof(Loader::NSOHeader)) {
        return nso;
    }

    Loader::NSOHeader header;
    std::memcpy(&header, nso.data(), sizeof(header));

    if (header.magic != Common::MakeMagic('N', 'S', 'O', '0')) {
        return nso;
    }

    const auto build_id_raw = Common::HexToString(header.build_id);
    const auto build_id = build_id_raw.substr(0, build_id_raw.find_last_not_of('0') + 1);

    if (Settings::values.dump_nso) {
        LOG_INFO(Loader, "Dumping NSO for name={}, build_id={}, title_id={:016X}", name, build_id,
                 title_id);
        const auto dump_dir = fs_controller.GetModificationDumpRoot(title_id);
        if (dump_dir != nullptr) {
            const auto nso_dir = GetOrCreateDirectoryRelative(dump_dir, "/nso");
            const auto file = nso_dir->CreateFile(fmt::format("{}-{}.nso", name, build_id));

            file->Resize(nso.size());
            file->WriteBytes(nso);
        }
    }

    LOG_INFO(Loader, "Patching NSO for name={}, build_id={}", name, build_id);

    auto out = nso;
    auto patches = CollectEmbeddedExeFSPatches(title_id, build_id);
    const auto patch_dirs = GetPatchDirs();
    if (!patch_dirs.empty()) {
        const auto ext_patches = CollectPatches(patch_dirs, build_id);
        patches.insert(patches.end(), ext_patches.begin(), ext_patches.end());
    } else if (patches.empty()) {
        LOG_DEBUG(Loader, "No mod directories found for title_id={:016X}", title_id);
    }

    const auto mod_source_name = [](const VirtualFile& patch_file) -> std::string {
        const auto dir = patch_file ? patch_file->GetContainingDirectory() : nullptr;
        const auto parent = dir ? dir->GetParentDirectory() : nullptr;
        return parent ? parent->GetName() : "Embedded ExeFS";
    };
    std::vector<std::vector<u8>> seen_patch_blobs;
    for (const auto& patch_file : patches) {
        if (!patch_file) {
            continue;
        }
        auto blob = patch_file->ReadAllBytes();
        if (std::find(seen_patch_blobs.begin(), seen_patch_blobs.end(), blob) !=
            seen_patch_blobs.end()) {
            continue;
        }
        seen_patch_blobs.push_back(std::move(blob));

        const auto ext = Common::ToLower(patch_file->GetExtension());
        if (ext == "ips") {
            LOG_INFO(Loader, "    - Applying IPS patch from mod \"{}\"",
                     mod_source_name(patch_file));
            const auto patched = PatchIPS(std::make_shared<VectorVfsFile>(std::move(out)), patch_file);
            out = patched != nullptr ? patched->ReadAllBytes() : nso;
        } else if (ext == "pchtxt") {
            LOG_INFO(Loader, "    - Applying IPSwitch patch from mod \"{}\"", mod_source_name(patch_file));
            const IPSwitchCompiler compiler{patch_file};
            const auto patched = compiler.Apply(std::make_shared<VectorVfsFile>(std::move(out)));
            out = patched != nullptr ? patched->ReadAllBytes() : nso;
        }
    }
    if (out.size() < sizeof(Loader::NSOHeader)) {
        return nso;
    }

    const auto is_auto_aspect_target_nso = [](std::string_view nso_name) noexcept -> bool {
        if (nso_name == "main") {
            return true;
        }
        return nso_name.size() == 7 && nso_name.starts_with("subsdk") &&
               nso_name[6] >= '0' && nso_name[6] <= '9';
    };

    if (Settings::values.auto_aspect_ratio_patch.GetValue() && is_auto_aspect_target_nso(name)) {
        const auto aspect = Settings::values.aspect_ratio.GetValue();
        if (aspect != Settings::AspectRatio::R16_9 &&
            aspect != Settings::AspectRatio::Stretch) {
            float window_ar = 16.0f / 9.0f;
            if (aspect == Settings::AspectRatio::Auto_Window) {
                const float active_ar =
                    Settings::values.active_window_aspect_ratio.load(std::memory_order_relaxed);
                if (active_ar >= 0.5f && active_ar <= 6.0f) {
                    window_ar = active_ar;
                }
            }
            const float target_aspect = Layout::AspectRatioWidthOverHeight(aspect, window_ar);
            if (std::abs(target_aspect - (16.0f / 9.0f)) > 0.005f) {
                const u32 target_bits = std::bit_cast<u32>(target_aspect);
                const u32 default_bits = std::bit_cast<u32>(16.0f / 9.0f);
                const u32 default_bits_alt = default_bits - 1;
                size_t patched_count = 0;

                auto is_plausible_camera_constant = [&](size_t pos, size_t seg_start, size_t seg_end) -> bool {
                    // Reject if surrounded by printable ASCII characters (embedded string table)
                    if (pos >= seg_start + 4 && pos + 8 <= seg_end) {
                        bool all_ascii = true;
                        for (size_t k = pos - 4; k < pos + 8; ++k) {
                            const u8 ch = out[k];
                            if (ch < 0x20 || ch > 0x7E) {
                                all_ascii = false;
                                break;
                            }
                        }
                        if (all_ascii) {
                            return false;
                        }
                    }
                    return true;
                };

                for (size_t seg_idx = 1; seg_idx <= 2 && seg_idx < header.segments.size(); ++seg_idx) {
                    const size_t seg_start = sizeof(Loader::NSOHeader) + header.segments[seg_idx].location;
                    const size_t seg_size = header.segments[seg_idx].size;
                    if (seg_start >= out.size() || seg_size < sizeof(u32)) {
                        continue;
                    }
                    const size_t seg_end = std::min(out.size(), seg_start + seg_size);
                    size_t seg_patched = 0;
                    const size_t max_seg_patches = (seg_idx == 1) ? 48 : 16;
                    for (size_t pos = seg_start; pos + sizeof(u32) <= seg_end && seg_patched < max_seg_patches; pos += sizeof(u32)) {
                        u32 val = 0;
                        std::memcpy(&val, out.data() + pos, sizeof(u32));
                        if ((val == default_bits || val == default_bits_alt) &&
                            is_plausible_camera_constant(pos, seg_start, seg_end)) {
                            std::memcpy(out.data() + pos, &target_bits, sizeof(u32));
                            ++seg_patched;
                            ++patched_count;
                        }
                    }
                }

                if (patched_count > 0) {
                    LOG_INFO(Loader, "    - Auto-patched {} 3D aspect ratio constants in '{}' to {:.4f}",
                             patched_count, name, target_aspect);
                }
            }
        }
    }

    std::memcpy(out.data(), &header, sizeof(header));
    return out;
}

bool PatchManager::HasNSOPatch(const BuildID& build_id_, std::string_view name) const {
    const auto load_dir = fs_controller.GetModificationLoadRoot(title_id);
    const auto sdmc_load_dir = fs_controller.GetSDMCModificationLoadRoot(title_id);
    const bool has_load_mods = load_dir != nullptr && (!load_dir->GetFiles().empty() || !load_dir->GetSubdirectories().empty());
    const bool has_sdmc_mods = sdmc_load_dir != nullptr && (!sdmc_load_dir->GetFiles().empty() || !sdmc_load_dir->GetSubdirectories().empty());

    const bool is_aspect_nso =
        name == "main" ||
        (name.size() == 7 && name.starts_with("subsdk") && name[6] >= '0' && name[6] <= '9');
    if (Settings::values.auto_aspect_ratio_patch.GetValue() && is_aspect_nso) {
        const auto aspect = Settings::values.aspect_ratio.GetValue();
        if (aspect != Settings::AspectRatio::R16_9 &&
            aspect != Settings::AspectRatio::Stretch) {
            if (aspect != Settings::AspectRatio::Auto_Window) {
                return true;
            }
            const float active_ar =
                Settings::values.active_window_aspect_ratio.load(std::memory_order_relaxed);
            if (active_ar <= 0.0f || std::abs(active_ar - (16.0f / 9.0f)) > 0.005f) {
                return true;
            }
        }
    }

    const auto build_id_raw = Common::HexToString(build_id_);
    const auto build_id = build_id_raw.substr(0, build_id_raw.find_last_not_of('0') + 1);

    if (!CollectEmbeddedExeFSPatches(title_id, build_id).empty()) {
        LOG_INFO(Loader, "Found embedded ExeFS NSO patch for build_id={}, name={}", build_id, name);
        return true;
    }

    if (!has_load_mods && !has_sdmc_mods) {
        return false;
    }

    LOG_INFO(Loader, "Querying NSO patch existence for build_id={}, name={}", build_id, name);

    const auto patch_dirs = GetPatchDirs();
    if (patch_dirs.empty()) {
        LOG_DEBUG(Loader, "Cannot load mods for title_id={:016X}", title_id);
        return false;
    }

    return !CollectPatches(patch_dirs, build_id).empty();
}

Core::Memory::CheatList PatchManager::CreateCheatList(const BuildID& build_id_) const {
    const auto patch_dirs = GetPatchDirs();
    if (patch_dirs.empty()) {
        LOG_DEBUG(Loader, "Cannot load mods for title_id={:016X}", title_id);
        return {};
    }

    const auto disabled = Settings::GetDisabledAddons(title_id);

    auto NormalizeCheatName = [](std::string_view s) -> std::string {
        while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '[')) {
            s.remove_prefix(1);
        }
        while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n' || s.back() == ']')) {
            s.remove_suffix(1);
        }
        return Common::ToLower(s);
    };

    const bool has_explicit_enabled_tags = std::any_of(disabled.cbegin(), disabled.cend(), [](const std::string& s) {
        return s.starts_with("__ENABLED__:");
    });

    // <mod dir> / <folder> / cheats / <build id>.txt
    Core::Memory::CheatList out;
    for (const auto& subdir : patch_dirs) {
        if (std::find(disabled.cbegin(), disabled.cend(), subdir->GetName()) == disabled.cend()) {
            if (auto cheats_dir = FindSubdirectoryCaseless(subdir, "cheats"); cheats_dir != nullptr) {
                auto res = ReadCheatFileFromFolder(title_id, build_id_, cheats_dir, true);
                if (!res) {
                    res = ReadCheatFileFromFolder(title_id, build_id_, cheats_dir, false);
                }
                if (res) {
                    std::set<std::string> dir_enabled;
                    bool has_dir_enabled = false;
                    if (auto efile = cheats_dir->GetFile("enabled_cheats.txt"); efile != nullptr) {
                        std::vector<u8> edata(efile->GetSize());
                        if (efile->Read(edata.data(), edata.size()) == edata.size()) {
                            std::istringstream iss{std::string(reinterpret_cast<const char*>(edata.data()), edata.size())};
                            std::string line;
                            while (std::getline(iss, line)) {
                                std::string norm = NormalizeCheatName(line);
                                if (!norm.empty()) {
                                    dir_enabled.insert(std::move(norm));
                                    has_dir_enabled = true;
                                }
                            }
                        }
                    }

                    for (auto& entry : res->cheats) {
                        const std::string cheat_name(entry.definition.readable_name.data());
                        if (cheat_name.empty()) continue;

                        const std::string norm_name = NormalizeCheatName(cheat_name);
                        bool is_active = false;
                        if (has_dir_enabled || has_explicit_enabled_tags) {
                            if (has_dir_enabled && dir_enabled.contains(norm_name)) {
                                is_active = true;
                            } else if (has_explicit_enabled_tags &&
                                       std::find(disabled.cbegin(), disabled.cend(), "__ENABLED__:" + cheat_name) != disabled.cend()) {
                                is_active = true;
                            }
                        } else {
                            const auto mod_name = subdir->GetName();
                            if (res->cheats.size() <= 2 && mod_name != "Cheats" && mod_name != "OnlineCheats") {
                                is_active = true;
                            } else {
                                is_active = false;
                            }
                        }

                        entry.enabled = is_active;
                    }
                    out.Append(std::move(*res));
                }
            }
        }
    }
    // Uncareless user-friendly loading of patches (must start with 'cheat_')
    // <mod dir> / <cheat file>.txt
    const auto load_dir = fs_controller.GetModificationLoadRoot(title_id);
    if (load_dir != nullptr) {
        for (auto const& f : load_dir->GetFiles()) {
            auto const name = f->GetName();
            if (name.starts_with("cheat_") && std::find(disabled.cbegin(), disabled.cend(), name) == disabled.cend()) {
                std::vector<u8> data(f->GetSize());
                if (f->Read(data.data(), data.size()) == data.size()) {
                    const Core::Memory::TextCheatParser parser{Settings::values.enable_cheats_by_default.GetValue()};
                    out.Append(parser.Parse(std::string_view(reinterpret_cast<const char*>(data.data()), data.size())));
                } else {
                    LOG_INFO(Common_Filesystem, "Failed to read cheats file for title_id={:016X}", title_id);
                }
            }
        }
    }

    // Scan dedicated cheats directory: user/cheats/<title_id>/
    const auto cheats_base_path = Common::FS::GetEdenPath(Common::FS::EdenPath::EdenDir) / "cheats";
    const auto title_str = fmt::format("{:016X}", title_id);
    const auto title_cheats_dir = cheats_base_path / title_str;
    const auto build_id_str = Common::HexToString(build_id_, true);
    const auto build_id_16 = (build_id_str.size() >= 16) ? build_id_str.substr(0, 16) : build_id_str;

    const auto load_base_path = Common::FS::GetEdenPath(Common::FS::EdenPath::LoadDir) / title_str / "cheats";
    const auto sdmc_base_path = Common::FS::GetEdenPath(Common::FS::EdenPath::SDMCDir);
    const auto atmo_cheats_dir = sdmc_base_path / "atmosphere" / "contents" / title_str / "cheats";
    const auto atmo_cheats_lower_dir = sdmc_base_path / "atmosphere" / "contents" / Common::ToLower(title_str) / "cheats";

    std::vector<std::filesystem::path> cheat_files_to_check;
    std::set<std::string> enabled_from_file;
    bool has_enabled_file = false;

    auto CheckDirForCheats = [&](const std::filesystem::path& dir_path) {
        std::error_code ec;
        if (!std::filesystem::is_directory(dir_path, ec)) {
            return;
        }
        const auto epath = dir_path / "enabled_cheats.txt";
        if (std::filesystem::is_regular_file(epath, ec)) {
            Common::FS::IOFile efile(epath, Common::FS::FileAccessMode::Read, Common::FS::FileType::TextFile);
            if (efile.IsOpen()) {
                std::vector<u8> edata(efile.GetSize());
                if (efile.Read(edata) == edata.size()) {
                    std::istringstream iss{std::string(reinterpret_cast<const char*>(edata.data()), edata.size())};
                    std::string line;
                    while (std::getline(iss, line)) {
                        while (!line.empty() && (line.back() == '\r' || line.back() == '\n' || line.back() == ' ')) {
                            line.pop_back();
                        }
                        while (!line.empty() && (line.front() == ' ' || line.front() == '\t')) {
                            line.erase(line.begin());
                        }
                        if (!line.empty()) {
                            enabled_from_file.insert(line);
                            has_enabled_file = true;
                        }
                    }
                }
            }
        }

        cheat_files_to_check.push_back(dir_path / (build_id_16 + ".txt"));
        cheat_files_to_check.push_back(dir_path / (Common::ToLower(build_id_16) + ".txt"));
        cheat_files_to_check.push_back(dir_path / (build_id_str + ".txt"));
        cheat_files_to_check.push_back(dir_path / (Common::ToLower(build_id_str) + ".txt"));
        cheat_files_to_check.push_back(dir_path / "cheats.txt");

        // Also scan any other .txt cheat files in this directory
        for (const auto& entry : std::filesystem::directory_iterator(dir_path, ec)) {
            if (entry.is_regular_file(ec) && entry.path().extension() == ".txt") {
                const auto fn = entry.path().filename().string();
                if (fn != "enabled_cheats.txt" && fn != "ATTRIBUTION.txt") {
                    cheat_files_to_check.push_back(entry.path());
                }
            }
        }
    };

    CheckDirForCheats(title_cheats_dir);
    CheckDirForCheats(load_base_path);
    CheckDirForCheats(atmo_cheats_dir);
    CheckDirForCheats(atmo_cheats_lower_dir);
    if (std::filesystem::exists(cheats_base_path / (title_str + ".txt"))) {
        cheat_files_to_check.push_back(cheats_base_path / (title_str + ".txt"));
    }



    auto MatchEnabled = [&](const std::string& name) -> bool {
        const std::string lower_name = NormalizeCheatName(name);
        for (const auto& ef : enabled_from_file) {
            const std::string lower_ef = NormalizeCheatName(ef);
            if (lower_name == lower_ef) {
                return true;
            }
        }
        return false;
    };

    for (const auto& c_path : cheat_files_to_check) {
        if (std::filesystem::exists(c_path)) {
            Common::FS::IOFile cfile(c_path, Common::FS::FileAccessMode::Read, Common::FS::FileType::TextFile);
            if (cfile.IsOpen()) {
                std::vector<u8> data(cfile.GetSize());
                if (cfile.Read(data) == data.size()) {
                    const Core::Memory::TextCheatParser parser{Settings::values.enable_cheats_by_default.GetValue()};
                    auto res = parser.Parse(std::string_view(reinterpret_cast<const char*>(data.data()), data.size()));
                    bool has_new_entries = false;
                    for (auto& entry : res.cheats) {
                        const std::string cheat_name(entry.definition.readable_name.data());
                        if (cheat_name.empty()) continue;

                        bool is_active = false;
                        if (has_enabled_file) {
                            is_active = MatchEnabled(cheat_name) ||
                                        (has_explicit_enabled_tags && std::find(disabled.cbegin(), disabled.cend(), "__ENABLED__:" + cheat_name) != disabled.cend());
                        } else if (has_explicit_enabled_tags) {
                            is_active = std::find(disabled.cbegin(), disabled.cend(), "__ENABLED__:" + cheat_name) != disabled.cend();
                        } else {
                            // Do NOT blindly activate cheats from external/atmosphere files by default.
                            // Cheats must be explicitly activated by the user in the Cheats dialog or enabled_cheats.txt.
                            is_active = false;
                        }

                        const bool already_exists = std::any_of(out.cheats.begin(), out.cheats.end(), [&](const Core::Memory::CheatEntry& existing) {
                            return std::string_view(existing.definition.readable_name.data()) == cheat_name;
                        });
                        if (!already_exists) {
                            entry.enabled = is_active;
                            has_new_entries = true;
                        } else {
                            entry.enabled = false;
                        }
                    }
                    if (has_new_entries) {
                        out.Append(std::move(res));
                    }
                }
            }
        }
    }

    return out;
}

static void ApplyLayeredFS(VirtualFile& romfs, u64 title_id, ContentRecordType type,
                           const Service::FileSystem::FileSystemController& fs_controller) {
    const auto load_dir = fs_controller.GetModificationLoadRoot(title_id);
    const auto sdmc_load_dir = fs_controller.GetSDMCModificationLoadRoot(title_id);
    const bool has_load_mods = load_dir != nullptr && (!load_dir->GetFiles().empty() || !load_dir->GetSubdirectories().empty());
    const bool has_sdmc_mods = sdmc_load_dir != nullptr && (!sdmc_load_dir->GetFiles().empty() || !sdmc_load_dir->GetSubdirectories().empty());
    if ((type != ContentRecordType::Program && type != ContentRecordType::Data &&
         type != ContentRecordType::HtmlDocument) ||
        (!has_load_mods && !has_sdmc_mods)) {
        return;
    }

    const auto disabled = Settings::GetDisabledAddons(title_id);
    std::vector<VirtualDir> patch_dirs;
    if (load_dir != nullptr) {
        patch_dirs = load_dir->GetSubdirectories();
    }
    if (sdmc_load_dir != nullptr && std::find(disabled.cbegin(), disabled.cend(), "SDMC") == disabled.cend()) {
        patch_dirs.push_back(sdmc_load_dir);
    }
    if (patch_dirs.empty()) {
        return;
    }
    SortPatchDirsByPriority(patch_dirs, load_dir);

    std::string loaded_main_build_id;
    if (type == ContentRecordType::Program) {
        std::scoped_lock lock{s_main_build_id_mutex};
        if (const auto it = s_loaded_main_build_ids.find(title_id);
            it != s_loaded_main_build_ids.end()) {
            loaded_main_build_id = it->second;
        }
    }

    const auto has_monolith_arh_archive = [](const VirtualDir& dir) -> bool {
        if (dir == nullptr) {
            return false;
        }
        for (const auto& file : dir->GetFiles()) {
            if (Common::ToLower(file->GetExtension()) == "arh") {
                return true;
            }
        }
        return false;
    };

    const auto has_version_mismatched_ips_with_arh = [&](const VirtualDir& subdir) -> bool {
        if (loaded_main_build_id.empty()) {
            return false;
        }
        const auto exefs_dir = FindSubdirectoryCaseless(subdir, "exefs");
        if (exefs_dir == nullptr) {
            return false;
        }
        bool has_ips = false;
        bool any_matches = false;
        for (const auto& file : exefs_dir->GetFiles()) {
            if (Common::ToLower(file->GetExtension()) != "ips") {
                continue;
            }
            has_ips = true;
            const auto name = file->GetName();
            const auto this_build_id =
                Common::ToUpper(fmt::format("{:0<64}", name.substr(0, name.find('.'))));
            if (this_build_id == loaded_main_build_id) {
                any_matches = true;
                break;
            }
        }
        if (!has_ips || any_matches) {
            return false;
        }
        return has_monolith_arh_archive(FindSubdirectoryCaseless(subdir, "romfs")) ||
               has_monolith_arh_archive(FindSubdirectoryCaseless(subdir, "romfslite"));
    };

    const u64 base_app_tid = title_id & ~0x1FFFULL;
    const auto mod_skip_key = [&](const VirtualDir& subdir) -> std::string {
        return (sdmc_load_dir != nullptr && subdir == sdmc_load_dir) ? std::string{"__SDMC__"}
                                                                      : subdir->GetName();
    };

    std::vector<VirtualDir> layers;
    std::vector<VirtualDir> layers_ext;
    layers.reserve(patch_dirs.size() + 1);
    layers_ext.reserve(patch_dirs.size() + 1);
    for (const auto& subdir : patch_dirs) {
        if (std::find(disabled.cbegin(), disabled.cend(), subdir->GetName()) != disabled.cend()) {
            continue;
        }
        const std::string skip_key = mod_skip_key(subdir);
        if (type == ContentRecordType::Program && has_version_mismatched_ips_with_arh(subdir)) {
            {
                std::scoped_lock lock{s_main_build_id_mutex};
                s_skipped_mismatched_program_mods[base_app_tid].insert(skip_key);
            }
            LOG_WARNING(Loader,
                        "Skipping version-mismatched LayeredFS mod '{}' for title {:016X}: none "
                        "of its ExeFS IPS patches match loaded main build_id {}",
                        subdir->GetName(), title_id, loaded_main_build_id);
            continue;
        }
        if (type == ContentRecordType::Data) {
            bool parent_skipped = false;
            {
                std::scoped_lock lock{s_main_build_id_mutex};
                if (const auto it = s_skipped_mismatched_program_mods.find(base_app_tid);
                    it != s_skipped_mismatched_program_mods.end()) {
                    parent_skipped = it->second.contains(skip_key);
                }
            }
            if (parent_skipped) {
                LOG_WARNING(Loader,
                            "Skipping companion DLC LayeredFS mod '{}' for DLC {:016X} "
                            "(base program {:016X} skipped version-mismatched mod)",
                            subdir->GetName(), title_id, base_app_tid);
                continue;
            }
        }

        auto romfs_dir = FindSubdirectoryCaseless(subdir, "romfs");
        if (romfs_dir != nullptr)
            layers.emplace_back(std::make_shared<CachedVfsDirectory>(std::move(romfs_dir)));

        // Support for romfslite introduced in Atmosphere 1.9.5
        auto romfslite_dir = FindSubdirectoryCaseless(subdir, "romfslite");
        if (romfslite_dir != nullptr)
            layers.emplace_back(std::make_shared<CachedVfsDirectory>(std::move(romfslite_dir)));

        auto ext_dir = FindSubdirectoryCaseless(subdir, "romfs_ext");
        if (ext_dir != nullptr)
            layers_ext.emplace_back(std::make_shared<CachedVfsDirectory>(std::move(ext_dir)));

        if (type == ContentRecordType::HtmlDocument) {
            auto manual_dir = FindSubdirectoryCaseless(subdir, "manual_html");
            if (manual_dir != nullptr)
                layers.emplace_back(std::make_shared<CachedVfsDirectory>(std::move(manual_dir)));
        }
    }

    // When there are no layers to apply, return early as there is no need to rebuild the RomFS
    if (layers.empty() && layers_ext.empty()) {
        return;
    }

    auto packed = BuildCachedLayeredRomFS(title_id, static_cast<u8>(type), romfs,
                                          std::move(layers), std::move(layers_ext));
    if (packed == nullptr) {
        return;
    }

    LOG_INFO(Loader, "    RomFS: LayeredFS patches applied successfully");
    romfs = std::move(packed);
}

void RepairDarkestDungeonFilelistIfCorrupted(VirtualFile& romfs, u64 title_id,
                                             ContentRecordType type) {
    // Some Darkest Dungeon repacks ship a complete RomFS whose root /filelist.csv
    // was accidentally overwritten with Shieldbreaker DLC's ~33 KB index.
    // Probe the RomFS root metadata cheaply first so healthy ROMs avoid ExtractRomFS entirely,
    // and cache synthesized indices on disk keyed by the RomFS metadata hash.
    constexpr u64 MIN_HEALTHY_FILELIST_BYTES = 128 * 1024;
    constexpr u64 MAX_CACHED_FILELIST_BYTES = 64 * 1024 * 1024;
    if (romfs == nullptr || type != ContentRecordType::Program ||
        !Common::Compat::HasQuirk(title_id, Common::Compat::Quirk::RepairDarkestDungeonFilelist)) {
        return;
    }

    // Fast path: inspect root /filelist.csv directly in the RomFS metadata without extracting VFS.
    const auto filelist_info = FindRomFSRootFile(romfs, "filelist.csv");
    if (!filelist_info || filelist_info->size >= MIN_HEALTHY_FILELIST_BYTES) {
        return;
    }
    if (!HasRomFSRootSubdirectory(romfs, "fe_flow") ||
        !HasRomFSRootSubdirectory(romfs, "colours")) {
        return;
    }

    const std::size_t orig_size = static_cast<std::size_t>(filelist_info->size);
    const auto raw_bytes =
        romfs->ReadBytes(orig_size, static_cast<std::size_t>(filelist_info->offset));
    const std::string_view content(reinterpret_cast<const char*>(raw_bytes.data()),
                                   raw_bytes.size());
    if (content.find("fe_flow/") != std::string_view::npos &&
        content.find("colours/base.colours.darkest") != std::string_view::npos) {
        return;
    }

    // Corrupted repack confirmed: try loading a previously synthesized filelist.csv from disk cache.
    std::filesystem::path cache_path;
    if (const auto romfs_hash = ComputeRomFSMetadataHash(romfs); romfs_hash.has_value()) {
        cache_path = Common::FS::GetEdenPath(Common::FS::EdenPath::CacheDir) / "romfs_repair" /
                     fmt::format("{:016X}_v1_{:016x}{:016x}_filelist.csv", title_id,
                                 (*romfs_hash)[0], (*romfs_hash)[1]);
    }

    std::vector<u8> csv_bytes;
    bool loaded_from_cache = false;
    if (!cache_path.empty()) {
        std::error_code ec;
        if (std::filesystem::is_regular_file(cache_path, ec) && !ec) {
            const auto cached_size = std::filesystem::file_size(cache_path, ec);
            if (!ec && cached_size >= MIN_HEALTHY_FILELIST_BYTES &&
                cached_size <= MAX_CACHED_FILELIST_BYTES) {
                std::ifstream cache_in(cache_path, std::ios::binary);
                if (cache_in.is_open()) {
                    csv_bytes.resize(static_cast<std::size_t>(cached_size));
                    cache_in.read(reinterpret_cast<char*>(csv_bytes.data()),
                                  static_cast<std::streamsize>(csv_bytes.size()));
                    if (cache_in.gcount() == static_cast<std::streamsize>(csv_bytes.size())) {
                        const std::string_view cached_view(
                            reinterpret_cast<const char*>(csv_bytes.data()), csv_bytes.size());
                        if (cached_view.find("fe_flow/") != std::string_view::npos &&
                            cached_view.find("colours/base.colours.darkest") !=
                                std::string_view::npos) {
                            loaded_from_cache = true;
                        }
                    }
                    if (!loaded_from_cache) {
                        csv_bytes.clear();
                    }
                }
            }
        }
    }

    auto extracted = ExtractRomFS(romfs);
    if (extracted == nullptr) {
        return;
    }

    std::size_t synthesized_entry_count = 0;
    if (!loaded_from_cache) {
        std::vector<std::pair<std::string, std::size_t>> entries;
        entries.reserve(9000);

        std::vector<std::pair<VirtualDir, std::string>> dir_stack;
        dir_stack.emplace_back(extracted, std::string{});
        while (!dir_stack.empty()) {
            auto [cur_dir, prefix] = std::move(dir_stack.back());
            dir_stack.pop_back();

            for (const auto& f : cur_dir->GetFiles()) {
                if (!f) {
                    continue;
                }
                const std::string name = f->GetName();
                if (prefix.empty() && name == "filelist.csv") {
                    continue;
                }
                entries.emplace_back(prefix + name, f->GetSize());
            }

            for (const auto& sub : cur_dir->GetSubdirectories()) {
                if (!sub) {
                    continue;
                }
                dir_stack.emplace_back(sub, prefix + sub->GetName() + "/");
            }
        }

        if (entries.size() < 1000) {
            return;
        }

        synthesized_entry_count = entries.size();
        std::sort(entries.begin(), entries.end(),
                  [](const auto& a, const auto& b) { return a.first < b.first; });

        std::string csv;
        csv.reserve(entries.size() * 96);
        for (const auto& [rel, sz] : entries) {
            if (rel.size() > 4 && rel.ends_with(".dds")) {
                fmt::format_to(std::back_inserter(csv), "{}.png,{},{}\r\n",
                               std::string_view(rel).substr(0, rel.size() - 4), rel, sz);
            } else {
                fmt::format_to(std::back_inserter(csv), "{},,{}\r\n", rel, sz);
            }
        }
        csv_bytes.assign(csv.begin(), csv.end());

        // Persist synthesized filelist.csv atomically to disk cache for future launches.
        if (!cache_path.empty()) {
            std::error_code ec;
            std::filesystem::create_directories(cache_path.parent_path(), ec);
            if (!ec) {
                auto tmp_path = cache_path;
                tmp_path += ".tmp";
                std::ofstream cache_out(tmp_path, std::ios::binary | std::ios::trunc);
                if (cache_out.is_open()) {
                    cache_out.write(reinterpret_cast<const char*>(csv_bytes.data()),
                                    static_cast<std::streamsize>(csv_bytes.size()));
                    cache_out.flush();
                    const bool write_ok = cache_out.good();
                    cache_out.close();
                    if (write_ok) {
                        std::filesystem::rename(tmp_path, cache_path, ec);
                        if (ec) {
                            std::error_code rm_ec;
                            std::filesystem::remove(cache_path, rm_ec);
                            ec.clear();
                            std::filesystem::rename(tmp_path, cache_path, ec);
                        }
                        if (ec) {
                            std::error_code rm_ec;
                            std::filesystem::remove(tmp_path, rm_ec);
                            LOG_WARNING(Loader,
                                        "    RomFS: Failed to commit Darkest Dungeon filelist cache '{}': {}",
                                        Common::FS::PathToUTF8String(cache_path), ec.message());
                        }
                    } else {
                        std::error_code rm_ec;
                        std::filesystem::remove(tmp_path, rm_ec);
                    }
                }
            }
        }
    }

    auto overlay_file = std::make_shared<VectorVfsFile>(std::move(csv_bytes), "filelist.csv");
    const std::size_t final_csv_size = overlay_file->GetSize();
    auto overlay_dir = std::make_shared<VectorVfsDirectory>(
        std::vector<VirtualFile>{std::move(overlay_file)}, std::vector<VirtualDir>{}, "");
    std::vector<VirtualDir> layers{std::move(overlay_dir), std::move(extracted)};
    auto layered = LayeredVfsDirectory::MakeLayeredDirectory(std::move(layers));
    auto packed = layered ? CreateRomFS(std::move(layered), nullptr) : nullptr;
    if (packed != nullptr) {
        if (loaded_from_cache) {
            LOG_INFO(Loader,
                     "    RomFS: Loaded cached Darkest Dungeon filelist.csv ({} bytes, replaced {} bytes) from {}",
                     final_csv_size, orig_size, Common::FS::PathToUTF8String(cache_path));
        } else {
            LOG_WARNING(Loader,
                        "    RomFS: Detected truncated/corrupted Darkest Dungeon filelist.csv ({} "
                        "bytes); synthesized and cached complete index ({} entries, {} bytes)",
                        orig_size, synthesized_entry_count, final_csv_size);
        }
        romfs = std::move(packed);
    }
}

VirtualFile PatchManager::PatchRomFS(const NCA* base_nca, VirtualFile base_romfs,
                                     ContentRecordType type, VirtualFile packed_update_raw,
                                     bool apply_layeredfs) const {
    const auto log_string = fmt::format("Patching RomFS for title_id={:016X}, type={:02X}",
                                        title_id, static_cast<u8>(type));
    if (type == ContentRecordType::Program || type == ContentRecordType::Data) {
        LOG_INFO(Loader, "{}", log_string);
    } else {
        LOG_DEBUG(Loader, "{}", log_string);
    }

    auto romfs = base_romfs;
    if (romfs == nullptr && base_nca != nullptr && base_nca->GetRomFS() != nullptr) {
        romfs = base_nca->GetRomFS();
    }
    if (romfs == nullptr) {
        const auto entry = content_provider.GetEntry(title_id, type);
        if (entry != nullptr && entry->GetRomFS() != nullptr) {
            romfs = entry->GetRomFS();
        }
    }

    // Game Updates (only apply to Program content)
    if (type == ContentRecordType::Program) {
        const auto update_tid = GetUpdateTitleID(title_id);
        const auto disabled = Settings::GetDisabledAddons(title_id);

        bool update_disabled = true;
        std::optional<u32> enabled_version;
        VirtualFile update_raw = nullptr;
        bool checked_external = false;
        bool checked_manual = false;

        const auto* content_union = content_provider.AsContentProviderUnion();
        if (content_union) {
            // First, check ExternalContentProvider
            const auto* external_provider = content_union->GetExternalProvider();
            if (external_provider) {
                const auto update_versions = external_provider->ListUpdateVersions(update_tid);

                if (!update_versions.empty()) {
                    checked_external = true;
                    for (const auto& update_entry : update_versions) {
                        if (!IsVersionedExternalUpdateDisabled(disabled, update_entry.version)) {
                            update_disabled = false;
                            enabled_version = update_entry.version;
                            update_raw = external_provider->GetEntryForVersion(update_tid, type, update_entry.version);
                            break;
                        }
                    }
                }
            }

            if (!checked_external) {
                const auto* manual_provider = static_cast<const ManualContentProvider*>(
                    content_union->GetSlotProvider(ContentProviderUnionSlot::FrontendManual));
                if (manual_provider) {
                    const auto manual_update_versions = manual_provider->ListUpdateVersions(update_tid);

                    if (!manual_update_versions.empty()) {
                        checked_manual = true;
                        for (const auto& update_entry : manual_update_versions) {
                            if (!IsVersionedExternalUpdateDisabled(disabled, update_entry.version)) {
                                update_disabled = false;
                                enabled_version = update_entry.version;
                                update_raw = manual_provider->GetEntryForVersion(update_tid, type, update_entry.version);
                                break;
                            }
                        }
                    }
                }
            }
        }

        if (!checked_external && !checked_manual) {
            const bool nand_disabled = std::find(disabled.cbegin(), disabled.cend(), "Update (NAND)") != disabled.cend();
            const bool sdmc_disabled = std::find(disabled.cbegin(), disabled.cend(), "Update (SDMC)") != disabled.cend();
            const bool generic_disabled = std::find(disabled.cbegin(), disabled.cend(), "Update") != disabled.cend();

            if (!nand_disabled && !sdmc_disabled && !generic_disabled) {
                update_disabled = false;
            }
            if (!update_disabled) {
                update_raw = content_provider.GetEntryRaw(update_tid, type);
            }
        } else if (update_disabled && content_union) {
            const bool nand_disabled = std::find(disabled.cbegin(), disabled.cend(), "Update (NAND)") != disabled.cend();
            const bool sdmc_disabled = std::find(disabled.cbegin(), disabled.cend(), "Update (SDMC)") != disabled.cend();

            if (!nand_disabled || !sdmc_disabled) {
                const auto nand_sdmc_entries = content_union->ListEntriesFilterOrigin(
                    std::nullopt, TitleType::Update, type, update_tid);

                for (const auto& [slot, entry] : nand_sdmc_entries) {
                    if (slot == ContentProviderUnionSlot::UserNAND ||
                        slot == ContentProviderUnionSlot::SysNAND) {
                        if (!nand_disabled) {
                            update_disabled = false;
                            update_raw = content_provider.GetEntryRaw(update_tid, type);
                            break;
                        }
                    } else if (slot == ContentProviderUnionSlot::SDMC) {
                        if (!sdmc_disabled) {
                            update_disabled = false;
                            update_raw = content_provider.GetEntryRaw(update_tid, type);
                            break;
                        }
                    }
                }
            }
        }

        const NCA* effective_base_nca = base_nca;
        std::shared_ptr<NCA> fallback_base_nca = nullptr;
        if (effective_base_nca == nullptr) {
            fallback_base_nca = content_provider.GetEntry(title_id, type);
            if (fallback_base_nca != nullptr) {
                effective_base_nca = fallback_base_nca.get();
            }
        }

        if (!update_disabled && update_raw != nullptr && effective_base_nca != nullptr) {
            const auto new_nca = std::make_shared<NCA>(update_raw, effective_base_nca);
            if (new_nca->GetStatus() == Loader::ResultStatus::Success &&
                new_nca->GetRomFS() != nullptr) {
                LOG_INFO(Loader, "    RomFS: Update ({}) applied successfully",
                         enabled_version.has_value() ? FormatTitleVersion(*enabled_version) :
                         FormatTitleVersion(content_provider.GetEntryVersion(update_tid).value_or(0)));
                romfs = new_nca->GetRomFS();
            } else {
                LOG_WARNING(Loader, "    RomFS: Update failed to construct delta RomFS, falling back to base RomFS");
            }
        } else if (!update_disabled && packed_update_raw != nullptr && effective_base_nca != nullptr) {
            const auto new_nca = std::make_shared<NCA>(packed_update_raw, effective_base_nca);
            if (new_nca->GetStatus() == Loader::ResultStatus::Success &&
                new_nca->GetRomFS() != nullptr) {
                LOG_INFO(Loader, "    RomFS: Update (PACKED) applied successfully");
                romfs = new_nca->GetRomFS();
            } else {
                LOG_WARNING(Loader, "    RomFS: Packed update failed to construct delta RomFS, falling back to base RomFS");
            }
        }
    }

    // Safety fallback: ensure romfs is never nullptr if any base RomFS is accessible
    if (romfs == nullptr) {
        if (base_romfs != nullptr) {
            romfs = base_romfs;
        } else if (base_nca != nullptr && base_nca->GetRomFS() != nullptr) {
            romfs = base_nca->GetRomFS();
        } else {
            const auto entry = content_provider.GetEntry(title_id, type);
            if (entry != nullptr && entry->GetRomFS() != nullptr) {
                romfs = entry->GetRomFS();
            }
        }
    }

    // LayeredFS
    if (apply_layeredfs && romfs != nullptr) {
        const auto load_dir = fs_controller.GetModificationLoadRoot(title_id);
        const auto sdmc_load_dir = fs_controller.GetSDMCModificationLoadRoot(title_id);
        const bool has_load_mods = load_dir != nullptr && (!load_dir->GetFiles().empty() || !load_dir->GetSubdirectories().empty());
        const bool has_sdmc_mods = sdmc_load_dir != nullptr && (!sdmc_load_dir->GetFiles().empty() || !sdmc_load_dir->GetSubdirectories().empty());
        if (has_load_mods || has_sdmc_mods) {
            ApplyLayeredFS(romfs, title_id, type, fs_controller);
        }
    }

    RepairDarkestDungeonFilelistIfCorrupted(romfs, title_id, type);

    LOG_DEBUG(Loader, "PatchRomFS: Finished RomFS for title_id={:016X}, type={:02X}, size={}",
             title_id, static_cast<u8>(type), romfs ? romfs->GetSize() : 0);
    return romfs;
}

std::vector<Patch> PatchManager::GetPatches(VirtualFile update_raw) const {
    if (title_id == 0) {
        return {};
    }

    std::vector<Patch> out;
    const auto disabled = Settings::GetDisabledAddons(title_id);

    // Game Updates
    const auto update_tid = GetUpdateTitleID(title_id);

    std::vector<Patch> external_update_patches;

    const auto* content_union = content_provider.AsContentProviderUnion();

    if (content_union) {
        // First, check ExternalContentProvider for updates
        const auto* external_provider = content_union->GetExternalProvider();
        if (external_provider) {
            const auto update_versions = external_provider->ListUpdateVersions(update_tid);

            for (const auto& update_entry : update_versions) {
                std::string version_str = update_entry.version_string;
                if (version_str.empty()) {
                    version_str = FormatTitleVersion(update_entry.version);
                }

                const auto update_disabled =
                    IsVersionedExternalUpdateDisabled(disabled, update_entry.version);

                Patch update_patch = {.enabled = !update_disabled,
                                      .name = "Update",
                                      .version = version_str,
                                      .type = PatchType::Update,
                                      .program_id = title_id,
                                      .title_id = update_tid,
                                      .source = PatchSource::External,
                                      .numeric_version = update_entry.version};

                external_update_patches.push_back(update_patch);
            }
        }

        const auto* manual_provider = static_cast<const ManualContentProvider*>(
            content_union->GetSlotProvider(ContentProviderUnionSlot::FrontendManual));
        if (manual_provider) {
            const auto manual_update_versions = manual_provider->ListUpdateVersions(update_tid);

            for (const auto& update_entry : manual_update_versions) {
                const bool dup = std::any_of(
                    external_update_patches.begin(), external_update_patches.end(),
                    [&](const Patch& p) { return p.numeric_version == update_entry.version; });
                if (dup) {
                    continue;
                }
                std::string version_str = update_entry.version_string;
                if (version_str.empty()) {
                    version_str = FormatTitleVersion(update_entry.version);
                }

                const auto update_disabled =
                    IsVersionedExternalUpdateDisabled(disabled, update_entry.version);


                Patch update_patch = {.enabled = !update_disabled,
                                      .name = "Update",
                                      .version = version_str,
                                      .type = PatchType::Update,
                                      .program_id = title_id,
                                      .title_id = update_tid,
                                      .source = PatchSource::External,
                                      .numeric_version = update_entry.version};

                external_update_patches.push_back(update_patch);
            }
            std::stable_sort(external_update_patches.begin(), external_update_patches.end(),
                             [](const Patch& a, const Patch& b) {
                                 return a.numeric_version > b.numeric_version;
                             });
        }

        if (external_update_patches.size() > 1) {
            bool found_enabled = false;
            for (auto& patch : external_update_patches) {
                if (patch.enabled) {
                    if (found_enabled) {
                        patch.enabled = false;
                    } else {
                        found_enabled = true;
                    }
                }
            }
        }

        for (auto& patch : external_update_patches) {
            out.push_back(std::move(patch));
        }

        const auto all_updates = content_union->ListEntriesFilterOrigin(
            std::nullopt, std::nullopt, ContentRecordType::Program, update_tid);

        for (const auto& [slot, entry] : all_updates) {
            (void)entry;
            if (slot == ContentProviderUnionSlot::External ||
                slot == ContentProviderUnionSlot::FrontendManual) {
                continue;
            }

            PatchSource source_type = PatchSource::Unknown;
            std::string source_suffix;

            switch (slot) {
                case ContentProviderUnionSlot::UserNAND:
                case ContentProviderUnionSlot::SysNAND:
                    source_type = PatchSource::NAND;
                    source_suffix = " (NAND)";
                    break;
                case ContentProviderUnionSlot::SDMC:
                    source_type = PatchSource::SDMC;
                    source_suffix = " (SDMC)";
                    break;
                default:
                    break;
            }

            std::string version_str;
            u32 numeric_ver = 0;
            const auto* slot_provider = content_union->GetSlotProvider(slot);
            version_str = GetUpdateVersionStringFromSlot(slot_provider, update_tid);

            if (slot_provider != nullptr) {
                const auto slot_ver = slot_provider->GetEntryVersion(update_tid);
                if (slot_ver.has_value()) {
                    numeric_ver = *slot_ver;
                    if (version_str.empty() && numeric_ver != 0) {
                        version_str = FormatTitleVersion(numeric_ver);
                    }
                }
            }

            std::string patch_name = "Update" + source_suffix;

            bool update_disabled =
                std::find(disabled.cbegin(), disabled.cend(), patch_name) != disabled.cend();

            Patch update_patch = {.enabled = !update_disabled,
                                  .name = patch_name,
                                  .version = version_str,
                                  .type = PatchType::Update,
                                  .program_id = title_id,
                                  .title_id = update_tid,
                                  .source = source_type,
                                  .numeric_version = numeric_ver};

            out.push_back(update_patch);
        }

        const bool has_update = std::any_of(out.begin(), out.end(), [](const Patch& p) {
            return p.type == PatchType::Update;
        });
        if (!has_update && update_raw != nullptr) {
            bool update_disabled = std::find(disabled.cbegin(), disabled.cend(), "Update") != disabled.cend();
            std::string ver_str = "PACKED";
            u32 num_ver = 0;
            const auto meta_ver = content_provider.GetEntryVersion(update_tid);
            if (meta_ver.has_value() && *meta_ver > 0) {
                num_ver = *meta_ver;
                ver_str = FormatTitleVersion(num_ver);
            }
            out.push_back({
                .enabled = !update_disabled,
                .name = "Update",
                .version = ver_str,
                .type = PatchType::Update,
                .program_id = title_id,
                .title_id = update_tid,
                .source = PatchSource::Packed,
                .numeric_version = num_ver,
            });
        }
    } else {
        PatchManager update{update_tid, fs_controller, content_provider};
        const auto metadata = update.GetControlMetadata();
        const auto& nacp = metadata.first;

        bool update_disabled =
            std::find(disabled.cbegin(), disabled.cend(), "Update") != disabled.cend();
        Patch update_patch = {.enabled = !update_disabled,
                              .name = "Update",
                              .version = "",
                              .type = PatchType::Update,
                              .program_id = title_id,
                              .title_id = title_id,
                              .source = PatchSource::Unknown,
                              .numeric_version = 0};

        if (nacp != nullptr) {
            update_patch.version = nacp->GetVersionString();
            const auto meta_ver = content_provider.GetEntryVersion(update_tid);
            if (meta_ver.has_value() && *meta_ver > 0) {
                update_patch.numeric_version = *meta_ver;
            }
            out.push_back(update_patch);
        } else {
            if (content_provider.HasEntry(update_tid, ContentRecordType::Program)) {
                const auto meta_ver = content_provider.GetEntryVersion(update_tid);
                if (meta_ver.value_or(0) == 0) {
                    out.push_back(update_patch);
                } else {
                    update_patch.version = FormatTitleVersion(*meta_ver);
                    update_patch.numeric_version = *meta_ver;
                    out.push_back(update_patch);
                }
            } else if (update_raw != nullptr) {
                const auto meta_ver = content_provider.GetEntryVersion(update_tid);
                if (meta_ver.has_value() && *meta_ver > 0) {
                    update_patch.version = FormatTitleVersion(*meta_ver);
                    update_patch.numeric_version = *meta_ver;
                } else {
                    update_patch.version = "PACKED";
                    update_patch.numeric_version = 0;
                }
                update_patch.source = PatchSource::Packed;
                out.push_back(update_patch);
            }
        }
    }

    // General Mods (LayeredFS and IPS)
    const auto mod_dir = fs_controller.GetModificationLoadRoot(title_id);
    if (mod_dir != nullptr) {
        for (auto const& f : mod_dir->GetFiles())
            if (auto const name = f->GetName(); name.starts_with("cheat_")) {
                auto const mod_disabled = std::find(disabled.begin(), disabled.end(), name) != disabled.end();
                out.push_back({
                    .enabled = !mod_disabled,
                    .name = name,
                    .version = "Cheats",
                    .type = PatchType::Mod,
                    .program_id = title_id,
                    .title_id = title_id,
                    .source = PatchSource::Unknown,
                    .location = f->GetFullPath(),
                });
            }

        for (const auto& mod : mod_dir->GetSubdirectories()) {
            std::string types;

            const auto exefs_dir = FindSubdirectoryCaseless(mod, "exefs");
            if (IsDirValidAndNonEmpty(exefs_dir)) {
                bool ips = false;
                bool ipswitch = false;
                bool layeredfs = false;

                for (const auto& file : exefs_dir->GetFiles()) {
                    const auto ext = Common::ToLower(file->GetExtension());
                    if (ext == "ips") {
                        ips = true;
                    } else if (ext == "pchtxt") {
                        ipswitch = true;
                    } else if (std::find(EXEFS_FILE_NAMES.begin(), EXEFS_FILE_NAMES.end(),
                                         file->GetName()) != EXEFS_FILE_NAMES.end()) {
                        layeredfs = true;
                    }
                }

                if (ips)
                    AppendCommaIfNotEmpty(types, "IPS");
                if (ipswitch)
                    AppendCommaIfNotEmpty(types, "IPSwitch");
                if (layeredfs)
                    AppendCommaIfNotEmpty(types, "LayeredExeFS");
            }
            if (Common::ToLower(mod->GetName()) == "romfs" || Common::ToLower(mod->GetName()) == "romfslite") {
                if (IsDirValidAndNonEmpty(mod)) {
                    AppendCommaIfNotEmpty(types, "LayeredFS");
                }
            } else if (Common::ToLower(mod->GetName()) == "exefs") {
                if (IsDirValidAndNonEmpty(mod)) {
                    AppendCommaIfNotEmpty(types, "LayeredExeFS");
                }
            } else if (Common::ToLower(mod->GetName()) == "cheats") {
                if (IsDirValidAndNonEmpty(mod)) {
                    AppendCommaIfNotEmpty(types, "Cheats");
                }
            }

            if (IsDirValidAndNonEmpty(FindSubdirectoryCaseless(mod, "romfs")) ||
                IsDirValidAndNonEmpty(FindSubdirectoryCaseless(mod, "romfslite")))
                AppendCommaIfNotEmpty(types, "LayeredFS");
            if (IsDirValidAndNonEmpty(FindSubdirectoryCaseless(mod, "romfs_ext")))
                AppendCommaIfNotEmpty(types, "ExtLayeredFS");
            if (IsDirValidAndNonEmpty(FindSubdirectoryCaseless(mod, "cheats")))
                AppendCommaIfNotEmpty(types, "Cheats");

            if (types.empty())
                continue;

            const auto mod_disabled = std::find(disabled.begin(), disabled.end(), mod->GetName()) != disabled.end();
            out.push_back({.enabled = !mod_disabled,
                           .name = mod->GetName(),
                           .version = types,
                           .type = PatchType::Mod,
                           .program_id = title_id,
                           .title_id = title_id,
                           .source = PatchSource::Unknown,
                           .location = mod->GetFullPath()});
        }
    }

    // SDMC mod directory (RomFS LayeredFS)
    const auto sdmc_mod_dir = fs_controller.GetSDMCModificationLoadRoot(title_id);
    if (sdmc_mod_dir != nullptr) {
        std::string types;
        if (IsDirValidAndNonEmpty(FindSubdirectoryCaseless(sdmc_mod_dir, "exefs")))
            AppendCommaIfNotEmpty(types, "LayeredExeFS");
        if (IsDirValidAndNonEmpty(FindSubdirectoryCaseless(sdmc_mod_dir, "romfs")) ||
            IsDirValidAndNonEmpty(FindSubdirectoryCaseless(sdmc_mod_dir, "romfslite")))
            AppendCommaIfNotEmpty(types, "LayeredFS");
        if (IsDirValidAndNonEmpty(FindSubdirectoryCaseless(sdmc_mod_dir, "romfs_ext")))
            AppendCommaIfNotEmpty(types, "ExtLayeredFS");

        if (!types.empty()) {
            const auto mod_disabled =
                std::find(disabled.begin(), disabled.end(), "SDMC") != disabled.end();
            out.push_back({.enabled = !mod_disabled,
                           .name = "SDMC",
                           .version = types,
                           .type = PatchType::Mod,
                           .program_id = title_id,
                           .title_id = title_id,
                           .source = PatchSource::Unknown});
        }
    }

    // DLC
    std::vector<ContentProviderEntry> dlc_match;
    bool has_external_dlc = false;
    bool has_nand_dlc = false;
    bool has_sdmc_dlc = false;
    bool has_other_dlc = false;
    const auto dlc_entries_with_origin =
        content_union->ListEntriesFilterOrigin(std::nullopt, TitleType::AOC, ContentRecordType::Data);

    dlc_match.reserve(dlc_entries_with_origin.size());
    for (const auto& [slot, entry] : dlc_entries_with_origin) {
        const auto base_tid = GetBaseTitleID(entry.title_id);
        const bool matches_base = base_tid == title_id;
        if (!matches_base) {
            LOG_DEBUG(Loader, "DLC {:016X} base {:016X} doesn't match title {:016X}",
                      entry.title_id, base_tid, title_id);
            continue;
        }

        const auto* slot_provider = content_union->GetSlotProvider(slot);
        if (slot_provider == nullptr) {
            continue;
        }

        auto nca = slot_provider->GetEntry(entry);
        if (!nca) {
            LOG_DEBUG(Loader, "Failed to get NCA for DLC {:016X}", entry.title_id);
            continue;
        }

        const auto status = nca->GetStatus();
        if (status != Loader::ResultStatus::Success) {
            LOG_DEBUG(Loader, "DLC {:016X} NCA has status {}", entry.title_id,
                      static_cast<int>(status));
            continue;
        }

        switch (slot) {
            case ContentProviderUnionSlot::External:
            case ContentProviderUnionSlot::FrontendManual:
                has_external_dlc = true;
                break;
            case ContentProviderUnionSlot::UserNAND:
            case ContentProviderUnionSlot::SysNAND:
                has_nand_dlc = true;
                break;
            case ContentProviderUnionSlot::SDMC:
                has_sdmc_dlc = true;
                break;
            default:
                has_other_dlc = true;
                break;
        }
        dlc_match.push_back(entry);
    }

    if (!dlc_match.empty()) {
        // Ensure sorted so DLC IDs show in order.
        std::sort(dlc_match.begin(), dlc_match.end());

        std::string list;
        for (size_t i = 0; i < dlc_match.size() - 1; ++i)
            list += fmt::format("{}, ", dlc_match[i].title_id & 0x7FF);

        list += fmt::format("{}", dlc_match.back().title_id & 0x7FF);

        const auto dlc_disabled =
            std::find(disabled.begin(), disabled.end(), "DLC") != disabled.end();
        PatchSource dlc_source = PatchSource::Unknown;
        if (has_external_dlc && !has_nand_dlc && !has_sdmc_dlc && !has_other_dlc) {
            dlc_source = PatchSource::External;
        } else if (has_nand_dlc && !has_external_dlc && !has_sdmc_dlc && !has_other_dlc) {
            dlc_source = PatchSource::NAND;
        } else if (has_sdmc_dlc && !has_external_dlc && !has_nand_dlc && !has_other_dlc) {
            dlc_source = PatchSource::SDMC;
        }

        out.push_back({.enabled = !dlc_disabled,
                       .name = "DLC",
                       .version = std::move(list),
                       .type = PatchType::DLC,
                       .program_id = title_id,
                       .title_id = dlc_match.back().title_id,
                       .source = dlc_source});
    }

    return out;
}

std::optional<u32> PatchManager::GetGameVersion() const {
    const auto update_tid = GetUpdateTitleID(title_id);
    if (content_provider.HasEntry(update_tid, ContentRecordType::Program)) {
        return content_provider.GetEntryVersion(update_tid);
    }

    return content_provider.GetEntryVersion(title_id);
}

PatchManager::Metadata PatchManager::GetControlMetadata() const {
    const u64 update_id = GetUpdateTitleID(title_id);
    auto update_control_nca = content_provider.GetEntry(update_id, ContentRecordType::Control);
    if (update_control_nca != nullptr) {
        auto res = ParseControlNCA(*update_control_nca);
        if (res.first != nullptr) {
            return res;
        }
    }

    auto base_control_nca = content_provider.GetEntry(title_id, ContentRecordType::Control);
    if (base_control_nca != nullptr) {
        return ParseControlNCA(*base_control_nca);
    }

    return {};
}

PatchManager::Metadata PatchManager::ParseControlNCA(const NCA& nca) const {
    const auto cache_key = MakeParsedControlCacheKey(nca);
    {
        std::scoped_lock lock{s_parsed_control_mutex};
        const auto it = s_parsed_control_cache.find(cache_key);
        if (it != s_parsed_control_cache.end()) {
            std::unique_ptr<NACP> cached_nacp;
            if (!it->second.nacp_bytes.empty()) {
                auto nacp_vfs = std::make_shared<VectorVfsFile>(it->second.nacp_bytes, it->second.nacp_name);
                cached_nacp = std::make_unique<NACP>(std::move(nacp_vfs));
            }
            return {std::move(cached_nacp), it->second.icon_file};
        }
    }

    const auto base_romfs = nca.GetRomFS();

    if (base_romfs == nullptr) {
        return {};
    }

    const auto romfs = PatchRomFS(&nca, base_romfs, ContentRecordType::Control);
    if (romfs == nullptr) {
        return {};
    }

    const auto extracted = ExtractRomFS(romfs);
    if (extracted == nullptr) {
        return {};
    }

    auto nacp_file = extracted->GetFile("control.nacp");
    if (nacp_file == nullptr) {
        nacp_file = extracted->GetFile("Control.nacp");
    }

    auto nacp = nacp_file == nullptr ? nullptr : std::make_unique<NACP>(nacp_file);

    // Get language code from settings
    const auto language_code = Service::Set::GetLanguageCodeFromIndex(
        static_cast<u32>(Settings::values.language_index.GetValue()));

    // Convert to application language and get priority list
    const auto application_language =
        Service::NS::ConvertToApplicationLanguage(language_code)
            .value_or(Service::NS::ApplicationLanguage::AmericanEnglish);
    const auto language_priority_list =
        Service::NS::GetApplicationLanguagePriorityList(application_language);

    // Convert to language names
    auto priority_language_names = FileSys::LANGUAGE_NAMES; // Copy
    if (language_priority_list) {
        for (size_t i = 0; i < priority_language_names.size(); ++i) {
            // Relies on FileSys::LANGUAGE_NAMES being in the same order as
            // Service::NS::ApplicationLanguage
            const auto language_index = static_cast<u8>(language_priority_list->at(i));

            if (language_index < FileSys::LANGUAGE_NAMES.size()) {
                priority_language_names[i] = FileSys::LANGUAGE_NAMES[language_index];
            } else {
                // Not a catastrophe, unlikely to happen
                LOG_WARNING(Loader, "Invalid language index {}", language_index);
            }
        }
    }

    // Get first matching icon
    VirtualFile icon_file;
    for (const auto& language : priority_language_names) {
        icon_file = extracted->GetFile(std::string("icon_").append(language).append(".dat"));
        if (icon_file != nullptr) {
            break;
        }
    }

    // Fallback: search for any icon file in extracted Control RomFS
    if (icon_file == nullptr) {
        for (const auto& file_item : extracted->GetFiles()) {
            if (file_item) {
                const auto& fname = file_item->GetName();
                if (fname.rfind("icon_", 0) == 0 || fname.find(".dat") != std::string::npos ||
                    fname.find("icon") != std::string::npos || fname.find("Icon") != std::string::npos) {
                    icon_file = file_item;
                    break;
                }
            }
        }
    }


    CachedParsedControl cached_entry;

    if (nacp_file != nullptr) {
        cached_entry.nacp_bytes = nacp_file->ReadAllBytes();
        cached_entry.nacp_name = nacp_file->GetName();
    }
    cached_entry.icon_file = icon_file;

    {
        std::scoped_lock lock{s_parsed_control_mutex};
        s_parsed_control_cache[cache_key] = std::move(cached_entry);
    }

    return {std::move(nacp), icon_file};

}

void PatchManager::ClearControlCache() {
    {
        std::scoped_lock lock{s_parsed_control_mutex};
        s_parsed_control_cache.clear();
    }
    {
        std::scoped_lock lock{s_main_build_id_mutex};
        s_loaded_main_build_ids.clear();
        s_skipped_mismatched_program_mods.clear();
        s_embedded_exefs_patches.clear();
    }
}

bool PatchManager::IsModSkippedForCurrentBuild(u64 title_id, std::string_view mod_name) {
    const u64 base_app_tid = title_id & ~0x1FFFULL;
    std::scoped_lock lock{s_main_build_id_mutex};
    const auto it = s_skipped_mismatched_program_mods.find(base_app_tid);
    if (it == s_skipped_mismatched_program_mods.end()) {
        return false;
    }
    return it->second.contains(std::string{mod_name});
}

[[nodiscard]] PatchManager::Metadata PatchManager::GetMetadataFromBaseOrUpdate(Core::System& system, u64 application_id) noexcept {
    const FileSys::PatchManager pm{application_id, system.GetFileSystemController(), system.GetContentProvider()};
    auto metadata = pm.GetControlMetadata();
    if (metadata.first != nullptr)
        return metadata;
    const FileSys::PatchManager pm_update{FileSys::GetUpdateTitleID(application_id), system.GetFileSystemController(), system.GetContentProvider()};
    return pm_update.GetControlMetadata();
}

} // namespace FileSys
