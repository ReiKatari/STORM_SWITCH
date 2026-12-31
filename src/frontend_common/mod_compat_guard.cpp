// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "frontend_common/mod_compat_guard.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <ctime>
#include <fstream>
#include <regex>
#include <system_error>

#include <fmt/format.h>
#include <nlohmann/json.hpp>

#include "common/fs/fs.h"
#include "common/fs/path_util.h"

namespace FrontendCommon {
namespace {

std::string ToUpperAscii(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        out.push_back(static_cast<char>(std::toupper(c)));
    }
    return out;
}

std::string ExtractVersionToken(std::string_view text) {
    static const std::regex kVerRegex(R"((?:^|[^0-9])v?([0-9]+\.[0-9]+(?:\.[0-9]+)?)(?:[^0-9]|$))",
                                      std::regex::ECMAScript | std::regex::icase);
    std::cmatch m;
    if (std::regex_search(text.data(), text.data() + text.size(), m, kVerRegex) && m.size() > 1) {
        return m[1].str();
    }
    return {};
}

bool IsHex64(std::string_view s) {
    if (s.size() < 32 || s.size() > 64) {
        return false;
    }
    return std::all_of(s.begin(), s.end(), [](unsigned char c) {
        return std::isxdigit(c) != 0;
    });
}

void CopyDirRecursive(const std::filesystem::path& src, const std::filesystem::path& dst) {
    std::error_code ec;
    if (!std::filesystem::exists(src, ec) || ec) {
        return;
    }
    std::filesystem::create_directories(dst, ec);
    std::filesystem::copy(src, dst,
                          std::filesystem::copy_options::recursive |
                              std::filesystem::copy_options::overwrite_existing,
                          ec);
}

std::string SanitizeLabel(std::string_view label) {
    std::string out;
    out.reserve(label.size());
    for (unsigned char c : label) {
        if (std::isalnum(c) || c == '_' || c == '-') {
            out.push_back(static_cast<char>(c));
        } else if (c == ' ') {
            out.push_back('_');
        }
    }
    return out.empty() ? std::string("backup") : out.substr(0, 32);
}

std::filesystem::path RollbackRoot(u64 title_id) {
    return Common::FS::GetEdenPath(Common::FS::EdenPath::StormDir) / "rollback_snapshots" /
           fmt::format("{:016x}", title_id);
}

void PruneSnapshots(const std::filesystem::path& root, size_t keep_newest = 5U) {
    std::error_code ec;
    if (!std::filesystem::is_directory(root, ec)) {
        return;
    }
    struct Entry {
        std::filesystem::path path;
        std::string name;
    };
    std::vector<Entry> dirs;
    for (const auto& e : std::filesystem::directory_iterator(root, ec)) {
        if (!ec && e.is_directory(ec)) {
            dirs.push_back(Entry{e.path(), e.path().filename().string()});
        }
    }
    if (dirs.size() <= keep_newest) {
        return;
    }
    std::sort(dirs.begin(), dirs.end(),
              [](const Entry& a, const Entry& b) { return a.name > b.name; });
    for (size_t i = keep_newest; i < dirs.size(); ++i) {
        std::filesystem::remove_all(dirs[i].path, ec);
    }
}

} // namespace

ModCompatReport CheckModCompatibility(const std::filesystem::path& mod_dir,
                                      std::string_view installed_game_version,
                                      std::string_view installed_build_id) {
    ModCompatReport report{};
    report.mod_name = mod_dir.filename().string();
    report.installed_game_version = std::string(installed_game_version);
    report.installed_build_id = ToUpperAscii(installed_build_id);

    std::error_code ec;
    if (!std::filesystem::is_directory(mod_dir, ec) || ec) {
        return report;
    }

    // 1. Inspect manifest.json / mod.json for explicit target game version.
    for (const char* fname : {"manifest.json", "mod.json"}) {
        const auto mf = mod_dir / fname;
        if (!std::filesystem::is_regular_file(mf, ec)) {
            continue;
        }
        std::ifstream ifs(mf);
        if (!ifs.is_open()) {
            continue;
        }
        try {
            const auto json = nlohmann::json::parse(ifs);
            for (const char* key : {"game_version", "target_version", "version"}) {
                if (json.contains(key) && json[key].is_string()) {
                    const auto v = ExtractVersionToken(json[key].get<std::string>());
                    if (!v.empty()) {
                        report.detected_mod_version = v;
                        break;
                    }
                }
            }
            if (json.contains("build_id") && json["build_id"].is_string()) {
                report.detected_build_id = ToUpperAscii(json["build_id"].get<std::string>());
            }
        } catch (const std::exception&) {
            continue;
        }
    }

    // 2. Inspect exefs / exefs_patches for .pchtxt @nsobid- and .ips build IDs.
    for (const auto& entry : std::filesystem::recursive_directory_iterator(
             mod_dir, std::filesystem::directory_options::skip_permission_denied, ec)) {
        if (ec || !entry.is_regular_file(ec)) {
            continue;
        }
        const auto ext = ToUpperAscii(entry.path().extension().string());
        if (ext == ".IPS" && report.detected_build_id.empty()) {
            const auto stem = entry.path().stem().string();
            if (IsHex64(stem)) {
                report.detected_build_id = ToUpperAscii(stem);
            }
        } else if (ext == ".PCHTXT" && report.detected_build_id.empty()) {
            std::ifstream ifs(entry.path());
            std::string line;
            for (int i = 0; i < 16 && std::getline(ifs, line); ++i) {
                if (line.starts_with("@nsobid-")) {
                    const auto bid = line.substr(8);
                    const auto trimmed = bid.substr(0, bid.find_first_of(" \t\r\n"));
                    if (IsHex64(trimmed)) {
                        report.detected_build_id = ToUpperAscii(trimmed);
                        break;
                    }
                }
            }
        }
    }

    // 3. Fallback to version token embedded in folder name.
    if (report.detected_mod_version.empty()) {
        report.detected_mod_version = ExtractVersionToken(report.mod_name);
    }

    if (!report.detected_build_id.empty() && !report.installed_build_id.empty()) {
        const size_t cmp_len =
            (std::min)(report.detected_build_id.size(), report.installed_build_id.size());
        if (cmp_len >= 16 && report.detected_build_id.compare(0, cmp_len, report.installed_build_id,
                                                              0, cmp_len) != 0) {
            report.status = ModCompatStatus::BuildIdMismatch;
            report.warning_text = fmt::format("BuildID mismatch: mod {} vs game {}",
                                              report.detected_build_id.substr(0, 16),
                                              report.installed_build_id.substr(0, 16));
            return report;
        }
        report.status = ModCompatStatus::Compatible;
    }

    if (!report.detected_mod_version.empty() && !report.installed_game_version.empty()) {
        const auto norm_inst = ExtractVersionToken(report.installed_game_version);
        if (!norm_inst.empty() && report.detected_mod_version != norm_inst) {
            report.status = ModCompatStatus::VersionMismatch;
            report.warning_text =
                fmt::format("Version mismatch: mod {} vs game {}", report.detected_mod_version,
                            norm_inst);
            return report;
        }
        if (report.status == ModCompatStatus::Unknown) {
            report.status = ModCompatStatus::Compatible;
        }
    }
    return report;
}

bool CreateRollbackSnapshot(u64 title_id, std::string_view label,
                            std::filesystem::path* out_path) {
    if (title_id == 0) {
        return false;
    }
    const auto now = std::chrono::system_clock::now();
    const std::time_t tt = std::chrono::system_clock::to_time_t(now);
    std::tm tm_buf{};
#ifdef _WIN32
    localtime_s(&tm_buf, &tt);
#else
    localtime_r(&tt, &tm_buf);
#endif
    char ts[32]{};
    std::strftime(ts, sizeof(ts), "%Y%m%d_%H%M%S", &tm_buf);
    const std::string clean_label = SanitizeLabel(label);

    const auto root = RollbackRoot(title_id);
    const auto snap_dir = root / fmt::format("{}_{}", ts, clean_label);
    std::error_code ec;
    std::filesystem::create_directories(snap_dir, ec);
    if (ec) {
        return false;
    }

    const auto tid_hex = fmt::format("{:016X}", title_id);
    const auto load_dir = Common::FS::GetEdenPath(Common::FS::EdenPath::LoadDir) / tid_hex;
    CopyDirRecursive(load_dir, snap_dir / "mods");

    const auto save_root = Common::FS::GetEdenPath(Common::FS::EdenPath::NANDDir) / "user" /
                           "save" / "0000000000000000";
    if (std::filesystem::is_directory(save_root, ec)) {
        for (const auto& profile : std::filesystem::directory_iterator(save_root, ec)) {
            if (!ec && profile.is_directory(ec)) {
                const auto title_save = profile.path() / fmt::format("{:016x}", title_id);
                if (std::filesystem::is_directory(title_save, ec)) {
                    CopyDirRecursive(title_save,
                                     snap_dir / "saves" / profile.path().filename());
                }
            }
        }
    }

    nlohmann::json meta{
        {"title_id", tid_hex},
        {"label", clean_label},
        {"timestamp", ts},
    };
    std::ofstream ofs(snap_dir / "snapshot.json", std::ios::trunc);
    if (ofs.is_open()) {
        ofs << meta.dump(2);
    }

    PruneSnapshots(root, 5U);
    if (out_path) {
        *out_path = snap_dir;
    }
    return true;
}

std::vector<RollbackSnapshotInfo> ListRollbackSnapshots(u64 title_id) {
    std::vector<RollbackSnapshotInfo> out;
    std::error_code ec;
    const auto root = RollbackRoot(title_id);
    if (!std::filesystem::is_directory(root, ec) || ec) {
        return out;
    }
    for (const auto& entry : std::filesystem::directory_iterator(root, ec)) {
        if (ec || !entry.is_directory(ec)) {
            continue;
        }
        RollbackSnapshotInfo info{};
        info.path = entry.path();
        info.label = entry.path().filename().string();
        const auto meta_file = entry.path() / "snapshot.json";
        if (std::filesystem::is_regular_file(meta_file, ec)) {
            std::ifstream ifs(meta_file);
            try {
                const auto j = nlohmann::json::parse(ifs);
                info.label = j.value("label", info.label);
                info.timestamp = j.value("timestamp", std::string{});
            } catch (const std::exception&) {
                info.timestamp = entry.path().filename().string().substr(0, 15);
            }
        }
        out.push_back(std::move(info));
    }
    std::sort(out.begin(), out.end(),
              [](const RollbackSnapshotInfo& a, const RollbackSnapshotInfo& b) {
                  return a.path.filename().string() > b.path.filename().string();
              });
    return out;
}

bool RestoreRollbackSnapshot(u64 title_id, const std::filesystem::path& snapshot_dir) {
    std::error_code ec;
    if (title_id == 0 || !std::filesystem::is_directory(snapshot_dir, ec) || ec) {
        return false;
    }
    const auto mods_bak = snapshot_dir / "mods";
    if (std::filesystem::is_directory(mods_bak, ec)) {
        const auto load_dir =
            Common::FS::GetEdenPath(Common::FS::EdenPath::LoadDir) / fmt::format("{:016X}", title_id);
        std::filesystem::remove_all(load_dir, ec);
        ec.clear();
        CopyDirRecursive(mods_bak, load_dir);
    }
    const auto saves_bak = snapshot_dir / "saves";
    if (std::filesystem::is_directory(saves_bak, ec)) {
        const auto save_root = Common::FS::GetEdenPath(Common::FS::EdenPath::NANDDir) / "user" /
                               "save" / "0000000000000000";
        for (const auto& profile : std::filesystem::directory_iterator(saves_bak, ec)) {
            if (!ec && profile.is_directory(ec)) {
                const auto dst =
                    save_root / profile.path().filename() / fmt::format("{:016x}", title_id);
                std::filesystem::create_directories(dst, ec);
                CopyDirRecursive(profile.path(), dst);
            }
        }
    }
    return true;
}

} // namespace FrontendCommon
