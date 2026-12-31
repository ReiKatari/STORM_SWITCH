// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/hle/service/game_fix_profiles.h"
#include "core/hle/service/game_fix_binary_registry.h"

#include <cstddef>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>
#include <zlib.h>

#include "common/fs/path_util.h"
#include "common/logging.h"

namespace Core {
namespace {

#include "game_fix_profiles_data.inc"

u64 ParseHexU64(const nlohmann::json& j) {
    if (j.is_number_unsigned()) {
        return j.get<u64>();
    }
    if (j.is_number_integer()) {
        const auto signed_val = j.get<s64>();
        return signed_val >= 0 ? static_cast<u64>(signed_val) : 0ULL;
    }
    if (j.is_string()) {
        const std::string& str = j.get_ref<const std::string&>();
        if (str.empty()) {
            return 0ULL;
        }
        char* end_ptr = nullptr;
        const unsigned long long parsed = std::strtoull(str.c_str(), &end_ptr, 16);
        if (end_ptr != str.c_str()) {
            return static_cast<u64>(parsed);
        }
    }
    return 0ULL;
}

std::string ReadStringField(const nlohmann::json& obj, const char* key) {
    const auto it = obj.find(key);
    if (it != obj.end() && it->is_string()) {
        return it->get<std::string>();
    }
    return {};
}

bool ParseProfilesJson(const std::string& json_text, std::vector<GameFixProfile>& out) {
    const nlohmann::json root = nlohmann::json::parse(json_text, nullptr, false);
    if (root.is_discarded() || !root.is_object()) {
        return false;
    }
    const auto profiles_it = root.find("profiles");
    if (profiles_it == root.end() || !profiles_it->is_array()) {
        return false;
    }

    std::vector<GameFixProfile> parsed;
    parsed.reserve(profiles_it->size());

    for (const auto& entry : *profiles_it) {
        if (!entry.is_object()) {
            continue;
        }
        const auto tid_it = entry.find("title_id");
        if (tid_it == entry.end()) {
            continue;
        }
        const u64 tid = ParseHexU64(*tid_it);
        if (tid == 0ULL) {
            continue;
        }

        GameFixProfile profile{};
        profile.title_id = tid;
        profile.game_name = ReadStringField(entry, "game_name");
        profile.issues_ru = ReadStringField(entry, "issues_ru");
        profile.issues_en = ReadStringField(entry, "issues_en");
        profile.fixes_ru = ReadStringField(entry, "fixes_ru");
        profile.fixes_en = ReadStringField(entry, "fixes_en");

        if (const auto ini_it = entry.find("ini_settings");
            ini_it != entry.end() && ini_it->is_object()) {
            profile.ini_settings.reserve(ini_it->size());
            for (const auto& [k, v] : ini_it->items()) {
                if (v.is_string()) {
                    profile.ini_settings.emplace(k, v.get<std::string>());
                }
            }
        }

        if (const auto alt_it = entry.find("alt_title_ids");
            alt_it != entry.end() && alt_it->is_array()) {
            profile.alt_title_ids.reserve(alt_it->size());
            for (const auto& alt_item : *alt_it) {
                const u64 alt_tid = ParseHexU64(alt_item);
                if (alt_tid != 0ULL) {
                    profile.alt_title_ids.push_back(alt_tid);
                }
            }
        }

        if (const auto vo_it = entry.find("vendor_overrides");
            vo_it != entry.end() && vo_it->is_object()) {
            for (const auto& [vendor, kv_obj] : vo_it->items()) {
                if (!kv_obj.is_object()) {
                    continue;
                }
                std::unordered_map<std::string, std::string> vendor_map;
                vendor_map.reserve(kv_obj.size());
                for (const auto& [k, v] : kv_obj.items()) {
                    if (v.is_string()) {
                        vendor_map.emplace(k, v.get<std::string>());
                    }
                }
                if (!vendor_map.empty()) {
                    profile.vendor_overrides.emplace(vendor, std::move(vendor_map));
                }
            }
        }

        if (const auto vp_it = entry.find("version_patches");
            vp_it != entry.end() && vp_it->is_array()) {
            profile.version_patches.reserve(vp_it->size());
            for (const auto& vp_item : *vp_it) {
                if (!vp_item.is_object()) {
                    continue;
                }
                GameFixProfile::VersionPatchMetadata meta{};
                meta.version_tag = ReadStringField(vp_item, "version_tag");
                meta.main_build_id = ReadStringField(vp_item, "main_build_id");
                if (const auto fps_it = vp_item.find("supported_fps_targets");
                    fps_it != vp_item.end() && fps_it->is_array()) {
                    for (const auto& fps_val : *fps_it) {
                        if (fps_val.is_number_unsigned()) {
                            meta.supported_fps_targets.push_back(fps_val.get<u32>());
                        } else if (fps_val.is_number_integer()) {
                            const auto s = fps_val.get<s64>();
                            if (s >= 0) {
                                meta.supported_fps_targets.push_back(static_cast<u32>(s));
                            }
                        }
                    }
                }
                if (const auto it = vp_item.find("timing_world_clock_offset"); it != vp_item.end()) {
                    meta.timing_world_clock_offset = ParseHexU64(*it);
                }
                if (const auto it = vp_item.find("render_scale_site_offset"); it != vp_item.end()) {
                    meta.render_scale_site_offset = ParseHexU64(*it);
                }
                if (const auto it = vp_item.find("dynamic_res_multiplier_offset");
                    it != vp_item.end()) {
                    meta.dynamic_res_multiplier_offset = ParseHexU64(*it);
                }
                meta.notes_ru = ReadStringField(vp_item, "notes_ru");
                meta.notes_en = ReadStringField(vp_item, "notes_en");
                profile.version_patches.push_back(std::move(meta));
            }
        }

        parsed.push_back(std::move(profile));
    }

    if (parsed.empty()) {
        return false;
    }

    out = std::move(parsed);
    return true;
}

bool LoadExternalOverrideProfiles(std::vector<GameFixProfile>& out) {
    try {
        const auto override_path =
            Common::FS::GetEdenPath(Common::FS::EdenPath::ConfigDir) / "game_fix_profiles.json";
        std::error_code ec;
        if (!std::filesystem::is_regular_file(override_path, ec) || ec) {
            return false;
        }
        std::ifstream ifs(override_path, std::ios::binary);
        if (!ifs.is_open()) {
            return false;
        }
        std::ostringstream oss;
        oss << ifs.rdbuf();
        if (ParseProfilesJson(oss.str(), out)) {
            LOG_INFO(Core, "Loaded {} GameFix profiles from external override JSON", out.size());
            return true;
        }
        LOG_WARNING(Core, "External game_fix_profiles.json override failed validation; using embedded asset");
    } catch (const std::exception& e) {
        LOG_WARNING(Core, "Failed to load external game_fix_profiles.json override ({}); using embedded asset",
                    e.what());
    }
    return false;
}

bool LoadEmbeddedProfiles(std::vector<GameFixProfile>& out) {
    std::string raw_json(kGameFixProfilesJsonRawSize, '\0');
    uLongf dest_len = static_cast<uLongf>(raw_json.size());
    const int rc = uncompress(
        reinterpret_cast<Bytef*>(raw_json.data()),
        &dest_len,
        kGameFixProfilesJsonZlib,
        static_cast<uLong>(kGameFixProfilesJsonZlibSize));
    if (rc != Z_OK) {
        LOG_ERROR(Core, "Failed to decompress embedded GameFix profiles JSON (zlib rc={})", rc);
        return false;
    }
    raw_json.resize(static_cast<std::size_t>(dest_len));
    if (!ParseProfilesJson(raw_json, out)) {
        LOG_ERROR(Core, "Failed to parse embedded GameFix profiles JSON");
        return false;
    }
    LOG_INFO(Core, "Lazily loaded {} GameFix profiles from embedded JSON asset", out.size());
    return true;
}

} // namespace

const std::vector<GameFixProfile>& GetGameFixProfiles() {
    static std::vector<GameFixProfile> s_loaded_profiles;
    static std::once_flag s_load_once;
    std::call_once(s_load_once, [] {
        if (!GameFixBinaryRegistry::LoadExternalBinary(s_loaded_profiles) &&
            !LoadExternalOverrideProfiles(s_loaded_profiles) &&
            !GameFixBinaryRegistry::LoadEmbedded(s_loaded_profiles)) {
            LoadEmbeddedProfiles(s_loaded_profiles);
        }
    });
    return s_loaded_profiles;
}

std::optional<GameFixProfile> FindGameFixProfileFast(u64 title_id) {
    return GameFixBinaryRegistry::FindExternalOrEmbedded(title_id);
}

bool ShouldMigrateStaleSwitch2Setting(const std::string& key_name,
                                      int current_value,
                                      int profile_value,
                                      bool is_switch2) noexcept {
    if (!is_switch2 || current_value == profile_value) {
        return false;
    }
    if (key_name == "Renderer\\nx2_sparse_texture_mode") {
        // Strict (1) -> Auto (0) resolves stale Switch 2 sparse texture flickering.
        return current_value == 1 && profile_value == 0;
    }
    if (key_name == "Renderer\\use_reactive_flushing" ||
        key_name == "Renderer\\vram_garbage_collection" ||
        key_name == "Renderer\\barrier_feedback_loops") {
        return current_value == 0 && profile_value == 1;
    }
    return false;
}

} // namespace Core
