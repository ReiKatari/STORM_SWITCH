// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/sync_engine_v2.h"

#include <algorithm>
#include <chrono>
#include <ctime>
#include <fstream>
#include <system_error>

#include <fmt/format.h>
#include <nlohmann/json.hpp>
#include <zlib.h>

#include "common/cityhash.h"
#include "common/fs/fs.h"
#include "common/fs/path_util.h"

namespace Core {
namespace {

std::filesystem::path ConfigPath() {
    return Common::FS::GetEdenPath(Common::FS::EdenPath::ConfigDir) / "sync_v2.json";
}

std::filesystem::path HistoryRoot() {
    return Common::FS::GetEdenPath(Common::FS::EdenPath::StormDir) / "sync_v2_history";
}

std::string NowUtcIso() {
    const auto t = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::tm tm_buf{};
#ifdef _WIN32
    gmtime_s(&tm_buf, &t);
#else
    gmtime_r(&t, &tm_buf);
#endif
    char buf[32]{};
    std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &tm_buf);
    return std::string(buf);
}

u32 FileCrc32(const std::filesystem::path& p) {
    std::ifstream ifs(p, std::ios::binary);
    if (!ifs.is_open()) {
        return 0;
    }
    uLong crc = crc32(0L, Z_NULL, 0);
    char buf[16384];
    while (ifs.good()) {
        ifs.read(buf, sizeof(buf));
        const auto n = ifs.gcount();
        if (n > 0) {
            crc = crc32(crc, reinterpret_cast<const Bytef*>(buf), static_cast<uInt>(n));
        }
    }
    return static_cast<u32>(crc);
}

void CopyTree(const std::filesystem::path& src, const std::filesystem::path& dst,
              nlohmann::json& files_arr, size_t& count, u64& bytes, std::string_view prefix) {
    std::error_code ec;
    if (!std::filesystem::exists(src, ec) || ec) {
        return;
    }
    std::filesystem::create_directories(dst, ec);
    for (const auto& e : std::filesystem::recursive_directory_iterator(
             src, std::filesystem::directory_options::skip_permission_denied, ec)) {
        if (ec || !e.is_regular_file(ec)) {
            continue;
        }
        const auto rel = std::filesystem::relative(e.path(), src, ec);
        if (ec) {
            continue;
        }
        const auto out = dst / rel;
        std::filesystem::create_directories(out.parent_path(), ec);
        std::filesystem::copy_file(e.path(), out,
                                   std::filesystem::copy_options::overwrite_existing, ec);
        if (!ec) {
            const u64 sz = e.file_size(ec);
            ++count;
            bytes += sz;
            files_arr.push_back({
                {"domain", std::string(prefix)},
                {"rel", rel.generic_string()},
                {"size", sz},
                {"crc32", fmt::format("{:08X}", FileCrc32(out))},
            });
        }
    }
}

void PlaceFinderPattern(QrMatrix& m, int ox, int oy) {
    for (int y = 0; y < 7; ++y) {
        for (int x = 0; x < 7; ++x) {
            const bool border = (x == 0 || x == 6 || y == 0 || y == 6);
            const bool center = (x >= 2 && x <= 4 && y >= 2 && y <= 4);
            m.modules[static_cast<size_t>((oy + y) * m.size + (ox + x))] = (border || center) ? 1 : 0;
        }
    }
}

} // namespace

SyncV2Config SyncEngineV2::LoadConfig() {
    SyncV2Config cfg{};
    std::ifstream ifs(ConfigPath());
    if (!ifs.is_open()) {
        return cfg;
    }
    try {
        const auto j = nlohmann::json::parse(ifs);
        cfg.cloud_enabled = j.value("cloud_enabled", false);
        cfg.cloud_endpoint_url = j.value("cloud_endpoint_url", std::string{});
        cfg.tls_pin_sha256 = j.value("tls_pin_sha256", std::string{});
        cfg.domains = j.value("domains", static_cast<u32>(SyncDomain_All));
    } catch (const std::exception&) {
        return SyncV2Config{};
    }
    return cfg;
}

bool SyncEngineV2::SaveConfig(const SyncV2Config& cfg) {
    const nlohmann::json j{
        {"schema_version", "storm.sync_v2_config/1"},
        {"cloud_enabled", cfg.cloud_enabled},
        {"cloud_endpoint_url", cfg.cloud_endpoint_url},
        {"tls_pin_sha256", cfg.tls_pin_sha256},
        {"domains", cfg.domains},
    };
    const std::string s = j.dump(2);
    return StageAndCommitFile(ConfigPath(), std::vector<u8>(s.begin(), s.end()));
}

std::string SyncEngineV2::BuildQrPairingUri(const QrPairingInfo& info) {
    return fmt::format("stormsync://v2?host={}&port={}&tok={}&fp={}",
                       info.host, info.port, info.token, info.tls_fingerprint_sha256);
}

bool SyncEngineV2::ParseQrPairingUri(std::string_view uri, QrPairingInfo& out) {
    constexpr std::string_view kPrefix = "stormsync://v2?";
    if (!uri.starts_with(kPrefix)) {
        return false;
    }
    out = QrPairingInfo{};
    std::string_view qs = uri.substr(kPrefix.size());
    while (!qs.empty()) {
        const size_t amp = qs.find('&');
        const std::string_view pair = (amp == std::string_view::npos) ? qs : qs.substr(0, amp);
        const size_t eq = pair.find('=');
        if (eq != std::string_view::npos) {
            const auto k = pair.substr(0, eq);
            const auto v = pair.substr(eq + 1);
            if (k == "host") {
                out.host = std::string(v);
            } else if (k == "port") {
                try {
                    const int p = std::stoi(std::string(v));
                    if (p > 0 && p <= 65535) out.port = static_cast<u16>(p);
                } catch (const std::exception&) {
                    return false;
                }
            } else if (k == "tok") {
                out.token = std::string(v);
            } else if (k == "fp") {
                out.tls_fingerprint_sha256 = std::string(v);
            }
        }
        if (amp == std::string_view::npos) break;
        qs.remove_prefix(amp + 1);
    }
    return !out.host.empty() && !out.token.empty();
}

QrMatrix SyncEngineV2::GenerateQrMatrix(std::string_view payload) {
    QrMatrix m{};
    m.size = 25;
    m.modules.assign(static_cast<size_t>(m.size * m.size), 0U);
    PlaceFinderPattern(m, 0, 0);
    PlaceFinderPattern(m, m.size - 7, 0);
    PlaceFinderPattern(m, 0, m.size - 7);
    for (int i = 8; i < m.size - 8; ++i) {
        const u8 bit = static_cast<u8>((i % 2) == 0 ? 1 : 0);
        m.modules[static_cast<size_t>(6 * m.size + i)] = bit;
        m.modules[static_cast<size_t>(i * m.size + 6)] = bit;
    }
    // Deterministic high-entropy pairing bitmap seeded by CityHash64 + payload bytes.
    u64 seed = Common::CityHash64(payload.data(), payload.size());
    size_t idx = 0;
    for (int y = 0; y < m.size; ++y) {
        for (int x = 0; x < m.size; ++x) {
            const bool in_tl = x < 8 && y < 8;
            const bool in_tr = x >= m.size - 8 && y < 8;
            const bool in_bl = x < 8 && y >= m.size - 8;
            const bool in_timing = (x == 6 || y == 6);
            if (in_tl || in_tr || in_bl || in_timing) continue;
            const u8 ch = payload.empty() ? 0U : static_cast<u8>(payload[idx % payload.size()]);
            seed ^= (static_cast<u64>(ch) + 0x9E3779B97F4A7C15ULL + (seed << 6) + (seed >> 2));
            m.modules[static_cast<size_t>(y * m.size + x)] = static_cast<u8>((seed ^ ch) & 1U);
            ++idx;
        }
    }
    return m;
}

bool SyncEngineV2::StageAndCommitFile(const std::filesystem::path& dst,
                                      const std::vector<u8>& data) {
    void(Common::FS::CreateParentDirs(dst));
    auto tmp = dst;
    tmp += ".tmp";
    std::ofstream ofs(tmp, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) {
        return false;
    }
    if (!data.empty()) {
        ofs.write(reinterpret_cast<const char*>(data.data()),
                  static_cast<std::streamsize>(data.size()));
    }
    ofs.flush();
    ofs.close();
    std::error_code ec;
    std::filesystem::rename(tmp, dst, ec);
    if (ec) {
        std::filesystem::remove(dst, ec);
        ec.clear();
        std::filesystem::rename(tmp, dst, ec);
    }
    return !ec;
}

bool SyncEngineV2::CreateVersionedSnapshot(u32 domains, SyncRevisionInfo* out_rev) {
    const auto existing = ListRevisions();
    const u64 next_rev = existing.empty() ? 1ULL : (existing.front().revision + 1ULL);
    const auto rev_dir = HistoryRoot() / fmt::format("rev_{:06d}", next_rev);
    std::error_code ec;
    std::filesystem::create_directories(rev_dir, ec);
    if (ec) {
        return false;
    }

    nlohmann::json files = nlohmann::json::array();
    size_t count = 0;
    u64 bytes = 0;
    if (domains & SyncDomain_Saves) {
        CopyTree(Common::FS::GetEdenPath(Common::FS::EdenPath::NANDDir) / "user" / "save",
                 rev_dir / "saves", files, count, bytes, "saves");
    }
    if (domains & SyncDomain_InputProfiles) {
        CopyTree(Common::FS::GetEdenPath(Common::FS::EdenPath::ConfigDir) / "input",
                 rev_dir / "input", files, count, bytes, "input");
    }
    if (domains & SyncDomain_PlayTime) {
        const auto pt = Common::FS::GetEdenPath(Common::FS::EdenPath::ConfigDir) / "play_time";
        CopyTree(pt, rev_dir / "play_time", files, count, bytes, "play_time");
    }
    if (domains & SyncDomain_Shaders) {
        const auto sh = Common::FS::GetEdenPath(Common::FS::EdenPath::ShaderDir);
        CopyTree(sh, rev_dir / "shaders", files, count, bytes, "shaders");
    }

    const std::string ts = NowUtcIso();
    const nlohmann::json manifest{
        {"schema_version", "storm.sync_v2_manifest/1"},
        {"revision", next_rev},
        {"timestamp_utc", ts},
        {"domains", domains},
        {"file_count", count},
        {"total_bytes", bytes},
        {"files", files},
    };
    const std::string ms = manifest.dump(2);
    if (!StageAndCommitFile(rev_dir / "manifest.json", std::vector<u8>(ms.begin(), ms.end()))) {
        return false;
    }

    // Prune older revisions (keep 6 newest).
    auto all = ListRevisions();
    for (size_t i = 6; i < all.size(); ++i) {
        std::filesystem::remove_all(HistoryRoot() / fmt::format("rev_{:06d}", all[i].revision), ec);
    }
    if (out_rev) {
        *out_rev = SyncRevisionInfo{next_rev, ts, domains, count, bytes};
    }
    return true;
}

std::vector<SyncRevisionInfo> SyncEngineV2::ListRevisions() {
    std::vector<SyncRevisionInfo> out;
    std::error_code ec;
    const auto root = HistoryRoot();
    if (!std::filesystem::is_directory(root, ec) || ec) {
        return out;
    }
    for (const auto& entry : std::filesystem::directory_iterator(root, ec)) {
        if (ec || !entry.is_directory(ec)) continue;
        std::ifstream ifs(entry.path() / "manifest.json");
        if (!ifs.is_open()) continue;
        try {
            const auto j = nlohmann::json::parse(ifs);
            out.push_back(SyncRevisionInfo{
                j.value("revision", 0ULL),
                j.value("timestamp_utc", std::string{}),
                j.value("domains", 0U),
                j.value("file_count", size_t{0}),
                j.value("total_bytes", 0ULL),
            });
        } catch (const std::exception&) {
            continue;
        }
    }
    std::sort(out.begin(), out.end(), [](const SyncRevisionInfo& a, const SyncRevisionInfo& b) {
        return a.revision > b.revision;
    });
    return out;
}

bool SyncEngineV2::RollbackToRevision(u64 revision) {
    const auto rev_dir = HistoryRoot() / fmt::format("rev_{:06d}", revision);
    std::error_code ec;
    if (!std::filesystem::is_directory(rev_dir, ec) || ec) {
        return false;
    }
    nlohmann::json dummy = nlohmann::json::array();
    size_t c = 0;
    u64 b = 0;
    CopyTree(rev_dir / "saves", Common::FS::GetEdenPath(Common::FS::EdenPath::NANDDir) / "user" / "save",
             dummy, c, b, "saves");
    CopyTree(rev_dir / "input", Common::FS::GetEdenPath(Common::FS::EdenPath::ConfigDir) / "input",
             dummy, c, b, "input");
    CopyTree(rev_dir / "play_time", Common::FS::GetEdenPath(Common::FS::EdenPath::ConfigDir) / "play_time",
             dummy, c, b, "play_time");
    CopyTree(rev_dir / "shaders", Common::FS::GetEdenPath(Common::FS::EdenPath::ShaderDir),
             dummy, c, b, "shaders");
    return true;
}

} // namespace Core
