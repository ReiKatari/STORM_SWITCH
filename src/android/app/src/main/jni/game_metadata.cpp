// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2023 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <mutex>
#include <ankerl/unordered_dense.h>
#include <regex>

#include "common/logging.h"
#include <set>
#include "common/android/android_common.h"
#include "common/android/id_cache.h"
#include "common/settings.h"
#include "common/string_util.h"
#include "core/core.h"
#include "core/crypto/key_manager.h"
#include "core/file_sys/fs_filesystem.h"
#include "core/file_sys/patch_manager.h"
#include "core/loader/loader.h"
#include "core/loader/nro.h"
#include "core/loader/nso.h"
#include "common/hex_util.h"
#include "native.h"
#include <fstream>
#include "common/fs/fs.h"
#include "common/fs/path_util.h"

namespace Common::FS {
#ifndef YuzuPath
using YuzuPath = EdenPath;
#endif
inline const std::filesystem::path& GetYuzuPath(EdenPath p) {
    return GetEdenPath(p);
}
} // namespace Common::FS

struct RomMetadata {
    std::string build_id;
    std::string title;
    u64 programId{0};
    u64 raw_program_id{0};
    std::string developer;
    std::string version;
    std::string internal_version;
    int addon_count{0};
    std::vector<u8> icon;
    bool isHomebrew{false};
    bool is_base_game{false};
    u64 file_size{0};
    u8 platform_flags{0};
};

static std::recursive_mutex s_metadata_mutex;
static ankerl::unordered_dense::map<std::string, RomMetadata> m_rom_metadata_cache;
static ankerl::unordered_dense::map<u64, int> m_aoc_count_cache;
static bool m_aoc_cache_valid = false;
static bool s_disk_cache_loaded = false;
static bool s_disk_cache_dirty = false;

static std::filesystem::path GetDiskCachePath() {
    return Common::FS::GetYuzuPath(Common::FS::YuzuPath::CacheDir) / "android_rom_metadata_v2.cache";
}

static void LoadDiskCache() {
    if (s_disk_cache_loaded) {
        return;
    }
    s_disk_cache_loaded = true;

    try {
        const auto cache_path = GetDiskCachePath();
        std::ifstream file(cache_path, std::ios::binary);
        if (!file.is_open()) {
            return;
        }

        u32 magic = 0;
        file.read(reinterpret_cast<char*>(&magic), sizeof(magic));
        if (magic != 0x53574D44) { // 'SWMD'
            return;
        }

        u32 ver = 0;
        file.read(reinterpret_cast<char*>(&ver), sizeof(ver));
        if (ver != 4) {
            LOG_INFO(Frontend, "ROM metadata cache version {} != 4; rebuilding cache with platform_flags", ver);
            return;
        }

        u32 count = 0;
        file.read(reinterpret_cast<char*>(&count), sizeof(count));

        for (u32 i = 0; i < count && file.good(); ++i) {
            u32 path_len = 0;
            file.read(reinterpret_cast<char*>(&path_len), sizeof(path_len));
            if (!file.good() || path_len > 65536) {
                break;
            }
            std::string entry_path(path_len, '\0');
            file.read(entry_path.data(), path_len);

            RomMetadata meta;
            file.read(reinterpret_cast<char*>(&meta.file_size), sizeof(meta.file_size));

            u32 title_len = 0;
            file.read(reinterpret_cast<char*>(&title_len), sizeof(title_len));
            meta.title.resize(title_len);
            if (title_len > 0) {
                file.read(meta.title.data(), title_len);
            }

            file.read(reinterpret_cast<char*>(&meta.programId), sizeof(meta.programId));
            file.read(reinterpret_cast<char*>(&meta.raw_program_id), sizeof(meta.raw_program_id));

            u32 dev_len = 0;
            file.read(reinterpret_cast<char*>(&dev_len), sizeof(dev_len));
            meta.developer.resize(dev_len);
            if (dev_len > 0) {
                file.read(meta.developer.data(), dev_len);
            }

            u32 ver_len = 0;
            file.read(reinterpret_cast<char*>(&ver_len), sizeof(ver_len));
            meta.version.resize(ver_len);
            if (ver_len > 0) {
                file.read(meta.version.data(), ver_len);
            }

            u32 iver_len = 0;
            file.read(reinterpret_cast<char*>(&iver_len), sizeof(iver_len));
            meta.internal_version.resize(iver_len);
            if (iver_len > 0) {
                file.read(meta.internal_version.data(), iver_len);
            }

            file.read(reinterpret_cast<char*>(&meta.addon_count), sizeof(meta.addon_count));

            u8 is_hb = 0, is_bg = 0;
            file.read(reinterpret_cast<char*>(&is_hb), sizeof(is_hb));
            file.read(reinterpret_cast<char*>(&is_bg), sizeof(is_bg));
            meta.isHomebrew = (is_hb != 0);
            meta.is_base_game = (is_bg != 0);

            u32 icon_len = 0;
            file.read(reinterpret_cast<char*>(&icon_len), sizeof(icon_len));
            if (icon_len > 0 && icon_len <= 10 * 1024 * 1024) {
                meta.icon.resize(icon_len);
                file.read(reinterpret_cast<char*>(meta.icon.data()), icon_len);
            }

            if (ver >= 3) {
                u32 bid_len = 0;
                file.read(reinterpret_cast<char*>(&bid_len), sizeof(bid_len));
                if (bid_len > 0 && bid_len <= 128) {
                    meta.build_id.resize(bid_len);
                    file.read(meta.build_id.data(), bid_len);
                }
            }
            if (ver >= 4) {
                file.read(reinterpret_cast<char*>(&meta.platform_flags), sizeof(meta.platform_flags));
            }

            if (file.good()) {
                m_rom_metadata_cache[entry_path] = std::move(meta);
            }
        }
    } catch (const std::exception& e) {
        LOG_WARNING(Frontend, "Failed to load ROM metadata disk cache: {}", e.what());
    }
}

static void SaveDiskCache() {
    if (!s_disk_cache_dirty) {
        return;
    }
    try {
        const auto cache_path = GetDiskCachePath();
        void(Common::FS::CreateParentDirs(cache_path));
        std::ofstream file(cache_path, std::ios::binary | std::ios::trunc);
        if (!file.is_open()) {
            return;
        }

        u32 magic = 0x53574D44; // 'SWMD'
        u32 ver = 4;
        u32 count = static_cast<u32>(m_rom_metadata_cache.size());

        file.write(reinterpret_cast<const char*>(&magic), sizeof(magic));
        file.write(reinterpret_cast<const char*>(&ver), sizeof(ver));
        file.write(reinterpret_cast<const char*>(&count), sizeof(count));

        for (const auto& [entry_path, meta] : m_rom_metadata_cache) {
            u32 path_len = static_cast<u32>(entry_path.size());
            file.write(reinterpret_cast<const char*>(&path_len), sizeof(path_len));
            file.write(entry_path.data(), path_len);

            file.write(reinterpret_cast<const char*>(&meta.file_size), sizeof(meta.file_size));

            u32 title_len = static_cast<u32>(meta.title.size());
            file.write(reinterpret_cast<const char*>(&title_len), sizeof(title_len));
            if (title_len > 0) {
                file.write(meta.title.data(), title_len);
            }

            file.write(reinterpret_cast<const char*>(&meta.programId), sizeof(meta.programId));
            file.write(reinterpret_cast<const char*>(&meta.raw_program_id), sizeof(meta.raw_program_id));

            u32 dev_len = static_cast<u32>(meta.developer.size());
            file.write(reinterpret_cast<const char*>(&dev_len), sizeof(dev_len));
            if (dev_len > 0) {
                file.write(meta.developer.data(), dev_len);
            }

            u32 ver_len = static_cast<u32>(meta.version.size());
            file.write(reinterpret_cast<const char*>(&ver_len), sizeof(ver_len));
            if (ver_len > 0) {
                file.write(meta.version.data(), ver_len);
            }

            u32 iver_len = static_cast<u32>(meta.internal_version.size());
            file.write(reinterpret_cast<const char*>(&iver_len), sizeof(iver_len));
            if (iver_len > 0) {
                file.write(meta.internal_version.data(), iver_len);
            }

            file.write(reinterpret_cast<const char*>(&meta.addon_count), sizeof(meta.addon_count));

            u8 is_hb = meta.isHomebrew ? 1 : 0;
            u8 is_bg = meta.is_base_game ? 1 : 0;
            file.write(reinterpret_cast<const char*>(&is_hb), sizeof(is_hb));
            file.write(reinterpret_cast<const char*>(&is_bg), sizeof(is_bg));

            u32 icon_len = static_cast<u32>(meta.icon.size());
            file.write(reinterpret_cast<const char*>(&icon_len), sizeof(icon_len));
            if (icon_len > 0) {
                file.write(reinterpret_cast<const char*>(meta.icon.data()), icon_len);
            }

            u32 bid_len = static_cast<u32>(meta.build_id.size());
            file.write(reinterpret_cast<const char*>(&bid_len), sizeof(bid_len));
            if (bid_len > 0) {
                file.write(meta.build_id.data(), bid_len);
            }
            file.write(reinterpret_cast<const char*>(&meta.platform_flags), sizeof(meta.platform_flags));
        }
        s_disk_cache_dirty = false;
    } catch (const std::exception& e) {
        LOG_WARNING(Frontend, "Failed to save ROM metadata disk cache: {}", e.what());
    }
}


static bool IsBaseVersion(std::string_view ver) {
    while (!ver.empty() && (ver.front() == 'v' || ver.front() == 'V' || std::isspace(static_cast<unsigned char>(ver.front())))) {
        ver.remove_prefix(1);
    }
    while (!ver.empty() && std::isspace(static_cast<unsigned char>(ver.back()))) {
        ver.remove_suffix(1);
    }
    return ver.empty() || ver == "0" || ver == "1.0" || ver == "1.0.0" || ver == "1.0.0.0" ||
           ver.starts_with("0.");
}

static std::string UrlDecodePath(std::string_view in) {
    std::string out;
    out.reserve(in.size());
    for (size_t i = 0; i < in.size(); ++i) {
        if (in[i] == '%' && i + 2 < in.size()) {
            int value = 0;
            auto hex = in.substr(i + 1, 2);
            if (std::from_chars(hex.data(), hex.data() + hex.size(), value, 16).ec == std::errc{}) {
                out += static_cast<char>(value);
                i += 2;
                continue;
            }
        }
        out += in[i];
    }
    return out;
}

static RomMetadata CacheRomMetadata(const std::string& raw_path) {
    std::string path = raw_path;
    if (path.starts_with("file://")) {
        path = UrlDecodePath(path.substr(7));
    } else if (!path.starts_with("content://")) {
        path = UrlDecodePath(path);
    }
    if (!Core::Crypto::KeyManager::Instance().AreKeysLoaded()) {
        Core::Crypto::KeyManager::Instance().ReloadKeys();
    }
    auto& instance = EmulationSession::GetInstance();
    auto* content_provider = instance.GetContentProvider();
    const auto file = Core::GetGameFileFromPath(instance.System().GetFilesystem(), path);
    if (file && content_provider) {
        content_provider->AddEntriesFromContainer(file);
    }
    if (auto loader = Loader::GetLoader(instance.System(), file, 0, 0); loader) {
        RomMetadata entry;
        loader->ReadTitle(entry.title);
        loader->ReadProgramId(entry.programId);
        loader->ReadIcon(entry.icon);

        u64 raw_pid = entry.programId;
        std::vector<u64> pids;
        loader->ReadProgramIds(pids);
        if (!pids.empty()) {
            for (const auto id : pids) {
                if ((id & 0xFFF) == 0 && (id & 0x800) == 0) {
                    raw_pid = id;
                    break;
                }
            }
        }
        if (raw_pid == 0) {
            std::regex id_regex(R"((?:0100|0400)[0-9a-fA-F]{12})");
            std::smatch match;
            if (std::regex_search(path, match, id_regex)) {
                try {
                    raw_pid = std::stoull(match.str(), nullptr, 16);
                } catch (const std::exception& e) {
                    LOG_DEBUG(Frontend, "Failed to parse program ID '{}' from path {}: {}",
                              match.str(), path, e.what());
                }
            }
        }

        entry.raw_program_id = raw_pid;
        const u64 base_tid = FileSys::GetBaseTitleID(raw_pid);
        const u64 update_tid = FileSys::GetUpdateTitleID(base_tid);
        entry.programId = base_tid;

        FileSys::NACP nacp{};
        bool has_embedded_nacp = (loader->ReadControlData(nacp) == Loader::ResultStatus::Success);

        const FileSys::PatchManager pm{
            base_tid,
            instance.System().GetFileSystemController(),
            instance.System().GetContentProvider()
        };
        const auto control = pm.GetControlMetadata();
        const auto game_version = pm.GetGameVersion();

        if (control.second != nullptr && control.second->GetSize() > 0) {
            entry.icon = control.second->ReadAllBytes();
        }

        // 1. Resolve internal numeric version directly from ContentProvider (Update TID / Base TID / PM)
        u32 internal_ver = instance.System().GetContentProvider().GetEntryVersion(update_tid).value_or(0);
        if (internal_ver == 0 && game_version.has_value() && *game_version > 0) {
            internal_ver = *game_version;
        }
        if (internal_ver == 0) {
            internal_ver = instance.System().GetContentProvider().GetEntryVersion(base_tid).value_or(0);
        }

        // 2. Resolve developer and display version from Control Metadata (Update NACP if update present, else base NACP)
        if (control.first != nullptr && !control.first->GetVersionString().empty()) {
            entry.version = control.first->GetVersionString();
            entry.developer = control.first->GetDeveloperName();
        } else if (has_embedded_nacp && !nacp.GetVersionString().empty()) {
            entry.version = nacp.GetVersionString();
            entry.developer = nacp.GetDeveloperName();
        } else {
            entry.developer = "";
        }

        // 3. Try highest priority Update patch from PatchManager / ContentProvider (including bundled container updates)
        FileSys::VirtualFile update_raw_file;
        loader->ReadUpdateRaw(update_raw_file);
        const auto all_patches = pm.GetPatches(update_raw_file);
        for (const auto& p : all_patches) {
            if (p.type == FileSys::PatchType::Update && p.enabled) {
                if (p.numeric_version > 0 && (internal_ver == 0 || p.numeric_version > internal_ver)) {
                    internal_ver = p.numeric_version;
                }
                if (IsBaseVersion(entry.version) && !p.version.empty() && p.version != "PACKED" && !p.version.starts_with("0.")) {
                    entry.version = p.version;
                }
                break;
            }
        }

        // Clean version string: remove leading 'v' / 'V' and whitespace
        while (entry.version.starts_with('v') || entry.version.starts_with('V')) {
            entry.version = entry.version.substr(1);
        }
        while (!entry.version.empty() && (entry.version.front() == ' ' || entry.version.front() == '\t')) {
            entry.version.erase(entry.version.begin());
        }
        while (!entry.version.empty() && (entry.version.back() == ' ' || entry.version.back() == '\t')) {
            entry.version.pop_back();
        }

        // 4. Try extracting paired or standalone version from leaf filename only (e.g. "(1.0.9 - 458752)")
        {
            auto url_decode = [](std::string_view in) -> std::string {
                std::string out;
                out.reserve(in.size());
                for (std::size_t i = 0; i < in.size(); ++i) {
                    if (in[i] == '%' && i + 2 < in.size()) {
                        int val = 0;
                        if (std::sscanf(std::string(in.substr(i + 1, 2)).c_str(), "%x", &val) == 1) {
                            out += static_cast<char>(val);
                            i += 2;
                            continue;
                        }
                    } else if (in[i] == '+') {
                        out += ' ';
                        continue;
                    }
                    out += in[i];
                }
                return out;
            };

            const std::string decoded_path = url_decode(path);
            auto get_filename_only = [](const std::string& full) -> std::string {
                auto pos = full.find_last_of("/\\");
                if (pos != std::string::npos && pos + 1 < full.size()) {
                    return full.substr(pos + 1);
                }
                return full;
            };

            const std::string fn = get_filename_only(decoded_path);

            static const std::regex pair_regex(R"([\(\[]([0-9]+\.[0-9]+(?:\.[0-9]+)*)\s*-\s*([0-9]+)(?:\s*-\s*[0-9A-Fa-f]+)?[\)\]])");
            static const std::regex bracket_ver_regex(R"([\[\(](?:v|ver|upd|update)?\s*([0-9]+\.[0-9]+(?:\.[0-9]+)*)[\]\)])", std::regex::icase);
            static const std::regex vnum_regex(R"([\[\(](?:v|ver|upd|update)?\s*([0-9]{5,9})[\]\)])", std::regex::icase);

            for (std::sregex_iterator it(fn.begin(), fn.end(), pair_regex), end_it; it != end_it; ++it) {
                const std::string cand_ver = (*it)[1].str();
                u32 cand_int_ver = 0;
                try {
                    cand_int_ver = std::stoul((*it)[2].str());
                } catch (const std::exception& e) {
                    LOG_DEBUG(Frontend, "Failed to parse candidate internal version '{}': {}",
                              (*it)[2].str(), e.what());
                }
                if (cand_int_ver > 0 && !IsBaseVersion(cand_ver)) {
                    entry.version = cand_ver;
                    internal_ver = cand_int_ver;
                    break;
                }
            }

            if (IsBaseVersion(entry.version) || internal_ver == 0) {
                for (std::sregex_iterator it(fn.begin(), fn.end(), pair_regex), end_it; it != end_it; ++it) {
                    const std::string cand_ver = (*it)[1].str();
                    if (!IsBaseVersion(cand_ver)) {
                        entry.version = cand_ver;
                        if (internal_ver == 0) {
                            try {
                                internal_ver = std::stoul((*it)[2].str());
                            } catch (const std::exception& e) {
                                LOG_DEBUG(Frontend, "Failed to parse fallback internal version '{}': {}",
                                          (*it)[2].str(), e.what());
                            }
                        }
                        break;
                    }
                }
            }

            if (IsBaseVersion(entry.version)) {
                for (std::sregex_iterator it(fn.begin(), fn.end(), bracket_ver_regex), end_it; it != end_it; ++it) {
                    const std::string cand = (*it)[1].str();
                    if (!IsBaseVersion(cand)) {
                        entry.version = cand;
                        break;
                    }
                }
            }

            if (internal_ver == 0) {
                for (std::sregex_iterator it(fn.begin(), fn.end(), vnum_regex), end_it; it != end_it; ++it) {
                    try {
                        unsigned long v = std::stoul((*it)[1].str());
                        if (v > 0 && v <= 4294967295UL) {
                            internal_ver = static_cast<u32>(v);
                            break;
                        }
                    } catch (const std::exception& e) {
                        LOG_DEBUG(Frontend, "Failed to parse bracketed version '{}': {}",
                                  (*it)[1].str(), e.what());
                    }
                }
            }
        }

        // 5. Format display version from internal numeric version if still base version
        if (IsBaseVersion(entry.version) && internal_ver > 0) {
            u32 update_num = internal_ver / 65536;
            if (update_num > 0) {
                entry.version = fmt::format("1.0.{}", update_num);
            } else {
                u32 major = (internal_ver >> 16) & 0xFF;
                u32 minor = (internal_ver >> 8) & 0xFF;
                u32 patch_val = internal_ver & 0xFF;
                if (major > 0 || minor > 0 || patch_val > 0) {
                    entry.version = fmt::format("{}.{}.{}", major, minor, patch_val);
                } else {
                    entry.version = "1.0.0";
                }
            }
        }

        if (entry.version.empty()) {
            entry.version = "1.0.0";
        }

        // 6. If internal_ver is 0 but display version is known (e.g. 1.0.9 or 1.0.0.13), calculate accurate internal version
        if (internal_ver == 0 && !IsBaseVersion(entry.version)) {
            int major = 1, minor = 0, patch_val = 0, build_val = 0;
            int scanned = std::sscanf(entry.version.c_str(), "%d.%d.%d.%d", &major, &minor, &patch_val, &build_val);
            if (scanned == 4 && major == 1 && minor == 0 && patch_val == 0 && build_val > 0) {
                internal_ver = static_cast<u32>(build_val * 65536);
            } else if (scanned >= 2) {
                if (major == 1 && minor == 0 && patch_val > 0) {
                    internal_ver = static_cast<u32>(patch_val * 65536);
                } else if (major >= 1) {
                    internal_ver = static_cast<u32>((major - 1) * 655360 + minor * 65536 + patch_val);
                }
            }
        }

        entry.internal_version = std::to_string(internal_ver);

        // Count DLC / Addons for this game from ContentProvider freshly so newly mounted DLCs are always included
        int aoc_count = 0;
        {
            const auto dlc_entries = instance.System().GetContentProvider().ListEntriesFilter(
                FileSys::TitleType::AOC, FileSys::ContentRecordType::Data);
            std::set<u64> unique_dlc_tids;
            for (const auto& dlc : dlc_entries) {
                if (FileSys::GetBaseTitleID(dlc.title_id) == base_tid) {
                    unique_dlc_tids.insert(dlc.title_id);
                }
            }
            aoc_count = static_cast<int>(unique_dlc_tids.size());
            if (auto it_aoc = m_aoc_count_cache.find(base_tid); it_aoc != m_aoc_count_cache.end()) {
                aoc_count = std::max(aoc_count, it_aoc->second);
            }
            m_aoc_count_cache[base_tid] = aoc_count;
        }
        if (aoc_count == 0) {
            auto prev_it = m_rom_metadata_cache.find(path);
            if (prev_it != m_rom_metadata_cache.end() && prev_it->second.addon_count > 0) {
                aoc_count = prev_it->second.addon_count;
            }
        }
        entry.addon_count = aoc_count;

        // Extract 16-hex-char Build ID directly from raw ExeFS main NSO header without PatchExeFS
        try {
            FileSys::VirtualDir target_exefs = nullptr;
            const auto update_nca = instance.System().GetContentProvider().GetEntry(
                update_tid, FileSys::ContentRecordType::Program);
            if (update_nca != nullptr) {
                target_exefs = update_nca->GetExeFS();
            }
            if (target_exefs == nullptr) {
                if (auto nca = loader->GetNCA(); nca != nullptr) {
                    target_exefs = nca->GetExeFS();
                }
            }
            if (target_exefs != nullptr) {
                auto main_file = target_exefs->GetFile("main");
                if (main_file == nullptr) {
                    main_file = target_exefs->GetFile("main.nso");
                }
                if (main_file != nullptr && main_file->GetSize() >= sizeof(Loader::NSOHeader)) {
                    Loader::NSOHeader header{};
                    if (main_file->ReadObject(&header, 0) == sizeof(Loader::NSOHeader)) {
                        if (header.magic == Common::MakeMagic('N', 'S', 'O', '0')) {
                            entry.build_id = Common::HexToString(header.build_id, true).substr(0, 16);
                        }
                    }
                }
            }
        } catch (const std::exception& e) {
            LOG_WARNING(Frontend, "Failed to extract NSO build ID for {}: {}", path, e.what());
        }

        if (loader->GetFileType() == Loader::FileType::NRO) {
            auto loader_nro = reinterpret_cast<Loader::AppLoader_NRO*>(loader.get());
            entry.isHomebrew = loader_nro->IsHomebrew();
            entry.is_base_game = true;
        } else {
            entry.isHomebrew = false;
            const auto ftype = loader->GetFileType();
            const bool is_xci = (ftype == Loader::FileType::XCI || ftype == Loader::FileType::XCZ);
            const bool is_nsp = (ftype == Loader::FileType::NSP || ftype == Loader::FileType::NSZ);
            bool bootable = false;
            if (is_xci) {
                bootable = true;
            } else if (is_nsp) {
                bootable = (raw_pid != 0 && (raw_pid & 0xFFF) == 0 && (raw_pid & 0x800) == 0);
                if (!bootable) {
                    bootable = Loader::IsBootableGameContainer(file, ftype);
                }
            } else {
                bootable = (raw_pid != 0 && (raw_pid & 0xFFF) == 0 && (raw_pid & 0x800) == 0);
            }
            entry.is_base_game = bootable;
        }
        u8 pflags = AndroidSwitch2::PlatformFlagNone;
        if (Common::IsSwitch2TitleId(entry.programId) || Common::IsSwitch2TitleId(entry.raw_program_id) ||
            Common::ToLower(path).ends_with(".nup")) {
            pflags |= AndroidSwitch2::PlatformFlagNativeSwitch2;
        }
        for (const auto id : pids) {
            if (Common::IsSwitch2TitleId(id)) {
                pflags |= Common::IsSwitch2TitleId(base_tid)
                              ? AndroidSwitch2::PlatformFlagNativeSwitch2
                              : AndroidSwitch2::PlatformFlagSwitch2EditionUpgrade;
            }
        }
        entry.platform_flags = pflags;
        entry.file_size = file ? file->GetSize() : 0;
        m_rom_metadata_cache[path] = entry;
        s_disk_cache_dirty = true;
        return entry;
    }
    return {};
}

static RomMetadata GetRomMetadata(const std::string& raw_path, bool reload = false) {
    std::scoped_lock lock{s_metadata_mutex};
    LoadDiskCache();
    std::string path = raw_path;
    if (path.starts_with("file://")) {
        path = UrlDecodePath(path.substr(7));
    } else if (!path.starts_with("content://")) {
        path = UrlDecodePath(path);
    }
    if (!reload) {
        if (auto it = m_rom_metadata_cache.find(path); it != m_rom_metadata_cache.end()) {
            return it->second;
        }
    }
    return CacheRomMetadata(raw_path);
}

namespace AndroidSwitch2 {
u8 GetCachedPlatformFlags(const std::string& raw_path) {
    std::scoped_lock lock{s_metadata_mutex};
    LoadDiskCache();
    std::string path = raw_path;
    if (path.starts_with("file://")) {
        path = UrlDecodePath(path.substr(7));
    } else if (!path.starts_with("content://")) {
        path = UrlDecodePath(path);
    }
    if (auto it = m_rom_metadata_cache.find(path); it != m_rom_metadata_cache.end()) {
        return it->second.platform_flags;
    }
    return PlatformFlagNone;
}
} // namespace AndroidSwitch2

extern "C" {

jboolean Java_org_yuzu_yuzu_1emu_utils_GameMetadata_getIsValid(JNIEnv* env, jobject obj, jstring jpath) {
    std::string path_str = Common::Android::GetJString(env, jpath);
    if (path_str.starts_with("file://")) {
        path_str = UrlDecodePath(path_str.substr(7));
    } else if (!path_str.starts_with("content://")) {
        path_str = UrlDecodePath(path_str);
    }
    const auto l_path = Common::ToLower(path_str);
    if (l_path.ends_with(".part") || l_path.ends_with(".tmp") ||
        l_path.ends_with(".crdownload") || l_path.ends_with(".downloading") ||
        l_path.ends_with(".incomplete") || l_path.ends_with(".!ut")) {
        return false;
    }

    {
        std::scoped_lock lock{s_metadata_mutex};
        LoadDiskCache();
        if (auto it = m_rom_metadata_cache.find(path_str); it != m_rom_metadata_cache.end()) {
            return static_cast<jboolean>(it->second.is_base_game || it->second.isHomebrew);
        }
    }

    if (!Core::Crypto::KeyManager::Instance().AreKeysLoaded()) {
        Core::Crypto::KeyManager::Instance().ReloadKeys();
    }

    if (auto const file = EmulationSession::GetInstance().System().GetFilesystem()->OpenFile(path_str, FileSys::OpenMode::Read); file) {
        if (file->GetSize() == 0) {
            return false;
        }
        if (auto loader = Loader::GetLoader(EmulationSession::GetInstance().System(), file); loader) {
            auto const file_type = loader->GetFileType();
            if (file_type == Loader::FileType::Unknown || file_type == Loader::FileType::Error)
                return false;

            if (file_type == Loader::FileType::NRO) {
                return true;
            }

            const bool is_xci = (file_type == Loader::FileType::XCI || file_type == Loader::FileType::XCZ);
            if (is_xci) {
                return true;
            }

            u64 program_id = 0;
            std::vector<u64> pids;
            loader->ReadProgramIds(pids);
            if (!pids.empty()) {
                for (const auto id : pids) {
                    if ((id & 0xFFF) == 0 && (id & 0x800) == 0) {
                        program_id = id;
                        break;
                    }
                }
            }
            if (program_id == 0) {
                loader->ReadProgramId(program_id);
            }

            if (program_id != 0 && (program_id & 0xFFF) == 0 && (program_id & 0x800) == 0) {
                return true;
            }

            // Exclude standalone Updates (0x800) and DLCs (0x001+)
            if (program_id != 0 && (program_id & 0xFFF) != 0) {
                return false;
            }

            const bool is_container = (file_type == Loader::FileType::NSP || file_type == Loader::FileType::NSZ);
            if (is_container) {
                return Loader::IsBootableGameContainer(file, file_type);
            }

            return false;
        }
    }
    return false;
}

jstring Java_org_yuzu_yuzu_1emu_utils_GameMetadata_getBuildId(JNIEnv* env, jobject obj, jstring jpath) {
    const auto meta = GetRomMetadata(Common::Android::GetJString(env, jpath));
    return Common::Android::ToJString(env, meta.build_id);
}

jstring Java_org_yuzu_yuzu_1emu_utils_GameMetadata_getTitle(JNIEnv* env, jobject obj, jstring jpath) {
    return Common::Android::ToJString(env, GetRomMetadata(Common::Android::GetJString(env, jpath)).title);
}

jstring Java_org_yuzu_yuzu_1emu_utils_GameMetadata_getProgramId(JNIEnv* env, jobject obj, jstring jpath) {
    const auto meta = GetRomMetadata(Common::Android::GetJString(env, jpath));
    return Common::Android::ToJString(env, fmt::format("{:016X}", meta.programId));
}

jboolean Java_org_yuzu_yuzu_1emu_utils_GameMetadata_isBaseGame(JNIEnv* env, jobject obj, jstring jpath) {
    const auto meta = GetRomMetadata(Common::Android::GetJString(env, jpath));
    return jboolean(meta.is_base_game);
}

jstring Java_org_yuzu_yuzu_1emu_utils_GameMetadata_getDeveloper(JNIEnv* env, jobject obj, jstring jpath) {
    return Common::Android::ToJString(env, GetRomMetadata(Common::Android::GetJString(env, jpath)).developer);
}

jstring Java_org_yuzu_yuzu_1emu_utils_GameMetadata_getVersion(JNIEnv* env, jobject obj, jstring jpath, jboolean jreload) {
    return Common::Android::ToJString(env, GetRomMetadata(Common::Android::GetJString(env, jpath), jreload).version);
}

jstring Java_org_yuzu_yuzu_1emu_utils_GameMetadata_getInternalVersion(JNIEnv* env, jobject obj, jstring jpath) {
    return Common::Android::ToJString(env, GetRomMetadata(Common::Android::GetJString(env, jpath)).internal_version);
}

jint Java_org_yuzu_yuzu_1emu_utils_GameMetadata_getAddonCount(JNIEnv* env, jobject obj, jstring jpath) {
    return jint(GetRomMetadata(Common::Android::GetJString(env, jpath)).addon_count);
}

jint Java_org_yuzu_yuzu_1emu_utils_GameMetadata_getModCount(JNIEnv* env, jobject obj, jstring jpath) {
    const auto meta = GetRomMetadata(Common::Android::GetJString(env, jpath));
    if (meta.programId == 0) {
        return 0;
    }
    const u64 base_tid = FileSys::GetBaseTitleID(meta.programId);
    if (base_tid == 0) {
        return 0;
    }
    try {
        auto& instance = EmulationSession::GetInstance();
        FileSys::PatchManager pm(base_tid, instance.System().GetFileSystemController(),
                                 instance.System().GetContentProvider());
        const auto patches = pm.GetPatches();
        std::set<std::string> unique_mods;
        for (const auto& patch : patches) {
            if (patch.type == FileSys::PatchType::Mod && patch.enabled) {
                unique_mods.insert(patch.name);
            }
        }
        if (unique_mods.empty()) {
            for (const auto& patch : patches) {
                if (patch.type == FileSys::PatchType::Mod) {
                    unique_mods.insert(patch.name);
                }
            }
        }
        return jint(unique_mods.size());
    } catch (const std::exception& e) {
        LOG_WARNING(Frontend, "Failed to count installed mods: {}", e.what());
        return 0;
    } catch (...) {
        LOG_WARNING(Frontend, "Failed to count installed mods with unknown exception");
        return 0;
    }
}

jbyteArray Java_org_yuzu_yuzu_1emu_utils_GameMetadata_getIcon(JNIEnv* env, jobject obj, jstring jpath) {
    auto icon_data = GetRomMetadata(Common::Android::GetJString(env, jpath)).icon;
    jbyteArray icon = env->NewByteArray(jsize(icon_data.size()));
    env->SetByteArrayRegion(icon, 0, env->GetArrayLength(icon), reinterpret_cast<jbyte*>(icon_data.data()));
    return icon;
}

jboolean Java_org_yuzu_yuzu_1emu_utils_GameMetadata_getIsHomebrew(JNIEnv* env, jobject obj, jstring jpath) {
    return jboolean(GetRomMetadata(Common::Android::GetJString(env, jpath)).isHomebrew);
}

jint Java_org_yuzu_yuzu_1emu_utils_GameMetadata_getPlatformFlags(JNIEnv* env, jobject obj, jstring jpath) {
    return static_cast<jint>(GetRomMetadata(Common::Android::GetJString(env, jpath)).platform_flags);
}

void Java_org_yuzu_yuzu_1emu_utils_GameMetadata_resetMetadata(JNIEnv* env, jobject obj) {
    std::scoped_lock lock{s_metadata_mutex};
    m_rom_metadata_cache.clear();
    m_aoc_count_cache.clear();
    m_aoc_cache_valid = false;
}

void Java_org_yuzu_yuzu_1emu_NativeLibrary_flushRomMetadataCache(JNIEnv* env, jobject jobj) {
    std::scoped_lock lock{s_metadata_mutex};
    SaveDiskCache();
}

jobjectArray Java_org_yuzu_yuzu_1emu_NativeLibrary_refreshGamesMetadataBatch(
    JNIEnv* env, jobject jobj, jobjectArray jpaths, jobjectArray jprogram_ids) {
    const jsize count = (jpaths != nullptr && jprogram_ids != nullptr)
                            ? std::min(env->GetArrayLength(jpaths), env->GetArrayLength(jprogram_ids))
                            : 0;
    jstring empty_str = Common::Android::ToJString(env, "");
    jobjectArray result = env->NewObjectArray(count * 3, Common::Android::GetStringClass(), empty_str);
    env->DeleteLocalRef(empty_str);
    if (count <= 0) {
        return result;
    }

    std::scoped_lock lock{s_metadata_mutex};
    LoadDiskCache();

    auto& instance = EmulationSession::GetInstance();
    const auto& cp = instance.System().GetContentProvider();

    ankerl::unordered_dense::map<u64, int> live_aoc_counts;
    {
        const auto dlc_entries = cp.ListEntriesFilter(
            FileSys::TitleType::AOC, FileSys::ContentRecordType::Data);
        ankerl::unordered_dense::map<u64, std::set<u64>> unique_dlcs;
        for (const auto& dlc : dlc_entries) {
            unique_dlcs[FileSys::GetBaseTitleID(dlc.title_id)].insert(dlc.title_id);
        }
        for (const auto& [base_tid, tids] : unique_dlcs) {
            live_aoc_counts[base_tid] = static_cast<int>(tids.size());
        }
    }

    ankerl::unordered_dense::map<u64, u32> live_update_versions;
    {
        const auto update_entries = cp.ListEntriesFilter(
            FileSys::TitleType::Update, FileSys::ContentRecordType::Program);
        for (const auto& upd : update_entries) {
            const u64 base_tid = FileSys::GetBaseTitleID(upd.title_id);
            const u32 ver = cp.GetEntryVersion(upd.title_id).value_or(0);
            if (auto it_u = live_update_versions.find(base_tid);
                it_u == live_update_versions.end() || ver > it_u->second) {
                live_update_versions[base_tid] = ver;
            }
        }
    }

    for (jsize i = 0; i < count; ++i) {
        auto* j_path = static_cast<jstring>(env->GetObjectArrayElement(jpaths, i));
        auto* j_pid = static_cast<jstring>(env->GetObjectArrayElement(jprogram_ids, i));
        const std::string raw_path = j_path ? Common::Android::GetJString(env, j_path) : std::string{};
        const std::string pid_str = j_pid ? Common::Android::GetJString(env, j_pid) : std::string{};
        if (j_path) env->DeleteLocalRef(j_path);
        if (j_pid) env->DeleteLocalRef(j_pid);

        std::string norm_path = raw_path;
        if (norm_path.starts_with("file://")) {
            norm_path = UrlDecodePath(norm_path.substr(7));
        } else if (!norm_path.starts_with("content://")) {
            norm_path = UrlDecodePath(norm_path);
        }

        u64 raw_pid = 0;
        if (!pid_str.empty()) {
            std::from_chars(pid_str.data(), pid_str.data() + pid_str.size(), raw_pid, 16);
        }
        const u64 base_tid = raw_pid != 0 ? FileSys::GetBaseTitleID(raw_pid) : 0;
        const auto upd_it = live_update_versions.find(base_tid);
        const u32 live_upd_ver = (upd_it != live_update_versions.end()) ? upd_it->second : 0;
        const auto aoc_it = live_aoc_counts.find(base_tid);
        const int live_aoc = (aoc_it != live_aoc_counts.end()) ? aoc_it->second : 0;

        std::string out_ver;
        std::string out_int_ver;
        std::string out_addons = "-1";

        if (auto it = m_rom_metadata_cache.find(norm_path); it != m_rom_metadata_cache.end()) {
            u32 cached_int_ver = 0;
            if (!it->second.internal_version.empty()) {
                std::from_chars(it->second.internal_version.data(),
                                it->second.internal_version.data() + it->second.internal_version.size(),
                                cached_int_ver, 10);
            }
            if (base_tid != 0 && live_upd_ver > 0 && live_upd_ver != cached_int_ver) {
                const auto refreshed = CacheRomMetadata(raw_path);
                out_ver = refreshed.version;
                out_int_ver = refreshed.internal_version;
                out_addons = std::to_string(refreshed.addon_count);
            } else {
                if (base_tid != 0 && live_aoc > 0 && live_aoc != it->second.addon_count) {
                    it->second.addon_count = live_aoc;
                    m_aoc_count_cache[base_tid] = std::max(live_aoc, m_aoc_count_cache[base_tid]);
                    s_disk_cache_dirty = true;
                }
                out_ver = it->second.version;
                out_int_ver = it->second.internal_version;
                out_addons = std::to_string(it->second.addon_count);
            }
        } else if (base_tid != 0 && (live_upd_ver > 0 || live_aoc > 0)) {
            const auto refreshed = CacheRomMetadata(raw_path);
            out_ver = refreshed.version;
            out_int_ver = refreshed.internal_version;
            out_addons = std::to_string(refreshed.addon_count);
        }

        jstring j_out_ver = Common::Android::ToJString(env, out_ver);
        jstring j_out_int = Common::Android::ToJString(env, out_int_ver);
        jstring j_out_add = Common::Android::ToJString(env, out_addons);
        env->SetObjectArrayElement(result, i * 3, j_out_ver);
        env->SetObjectArrayElement(result, i * 3 + 1, j_out_int);
        env->SetObjectArrayElement(result, i * 3 + 2, j_out_add);
        env->DeleteLocalRef(j_out_ver);
        env->DeleteLocalRef(j_out_int);
        env->DeleteLocalRef(j_out_add);
    }

    return result;
}

} // extern "C"
