// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "qt_common/game_list/library_index_db.h"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <thread>

#include <QBuffer>
#include <QFile>
#include <QImage>
#include <fmt/format.h>
#include <zlib.h>

#include "common/fs/fs.h"
#include "common/fs/path_util.h"

namespace {
constexpr u32 DB_MAGIC = 0x42444C53U; // "SLDB"
constexpr u32 DB_VERSION = 1U;

struct DbHeader {
    u32 magic{};
    u32 version{};
    u32 entry_count{};
    u32 crc32{};
    u32 payload_size{};
};

std::filesystem::path DbPath() {
    return Common::FS::GetEdenPath(Common::FS::EdenPath::CacheDir) / "game_list" / "library_index.db";
}

std::filesystem::path WebpIconPath(u64 title_id) {
    return Common::FS::GetEdenPath(Common::FS::EdenPath::CacheDir) / "game_list" / "icons_webp" /
           fmt::format("{:016x}.webp", title_id);
}

void AppendU64(std::vector<u8>& buf, u64 v) {
    const size_t pos = buf.size();
    buf.resize(pos + 8);
    std::memcpy(buf.data() + pos, &v, 8);
}

void AppendStr(std::vector<u8>& buf, const std::string& s) {
    const u32 len = static_cast<u32>(s.size());
    const size_t pos = buf.size();
    buf.resize(pos + 4 + len);
    std::memcpy(buf.data() + pos, &len, 4);
    if (len > 0) {
        std::memcpy(buf.data() + pos + 4, s.data(), len);
    }
}

bool ReadU64(const u8*& ptr, const u8* end, u64& out) {
    if (static_cast<size_t>(end - ptr) < 8) {
        return false;
    }
    std::memcpy(&out, ptr, 8);
    ptr += 8;
    return true;
}

bool ReadStr(const u8*& ptr, const u8* end, std::string& out) {
    if (static_cast<size_t>(end - ptr) < 4) {
        return false;
    }
    u32 len = 0;
    std::memcpy(&len, ptr, 4);
    ptr += 4;
    if (len > static_cast<u32>(end - ptr)) {
        return false;
    }
    out.assign(reinterpret_cast<const char*>(ptr), len);
    ptr += len;
    return true;
}
} // namespace

bool LibraryIndexDb::LoadAll(EntryMap& out_entries) {
    const auto path = DbPath();
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs.is_open()) {
        return false;
    }
    DbHeader hdr{};
    ifs.read(reinterpret_cast<char*>(&hdr), sizeof(hdr));
    if (!ifs || hdr.magic != DB_MAGIC || hdr.version != DB_VERSION || hdr.payload_size > (64U << 20)) {
        return false;
    }
    std::vector<u8> payload(hdr.payload_size);
    if (hdr.payload_size > 0) {
        ifs.read(reinterpret_cast<char*>(payload.data()),
                 static_cast<std::streamsize>(hdr.payload_size));
        if (!ifs) {
            return false;
        }
        const u32 crc = static_cast<u32>(
            crc32(crc32(0L, Z_NULL, 0), payload.data(), static_cast<uInt>(payload.size())));
        if (crc != hdr.crc32) {
            return false;
        }
    }
    EntryMap parsed;
    parsed.reserve(hdr.entry_count);
    const u8* ptr = payload.data();
    const u8* end = ptr + payload.size();
    for (u32 i = 0; i < hdr.entry_count; ++i) {
        std::string key;
        GameListWorker::CachedGameMetadata m{};
        if (!ReadStr(ptr, end, key) || !ReadU64(ptr, end, m.file_size) ||
            !ReadU64(ptr, end, m.mtime) || !ReadU64(ptr, end, m.program_id) ||
            !ReadStr(ptr, end, m.name) || !ReadStr(ptr, end, m.file_type_string) ||
            !ReadStr(ptr, end, m.patch_versions) || !ReadStr(ptr, end, m.file_version) ||
            !ReadStr(ptr, end, m.addons_text) || static_cast<size_t>(end - ptr) < 2) {
            return false;
        }
        m.is_bootable = ptr[0] != 0;
        m.platform_flags = ptr[1];
        ptr += 2;
        parsed.emplace(std::move(key), std::move(m));
    }
    out_entries = std::move(parsed);
    return true;
}

bool LibraryIndexDb::SaveAll(const EntryMap& entries) {
    std::vector<u8> payload;
    payload.reserve(entries.size() * 128U);
    for (const auto& [path, m] : entries) {
        AppendStr(payload, path);
        AppendU64(payload, m.file_size);
        AppendU64(payload, m.mtime);
        AppendU64(payload, m.program_id);
        AppendStr(payload, m.name);
        AppendStr(payload, m.file_type_string);
        AppendStr(payload, m.patch_versions);
        AppendStr(payload, m.file_version);
        AppendStr(payload, m.addons_text);
        payload.push_back(m.is_bootable ? 1U : 0U);
        payload.push_back(m.platform_flags);
    }
    DbHeader hdr{
        .magic = DB_MAGIC,
        .version = DB_VERSION,
        .entry_count = static_cast<u32>(entries.size()),
        .crc32 = static_cast<u32>(
            crc32(crc32(0L, Z_NULL, 0), payload.data(), static_cast<uInt>(payload.size()))),
        .payload_size = static_cast<u32>(payload.size()),
    };
    const auto dst = DbPath();
    void(Common::FS::CreateParentDirs(dst));
    auto wal = dst;
    wal += ".wal";
    std::ofstream ofs(wal, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) {
        return false;
    }
    ofs.write(reinterpret_cast<const char*>(&hdr), sizeof(hdr));
    if (!payload.empty()) {
        ofs.write(reinterpret_cast<const char*>(payload.data()),
                  static_cast<std::streamsize>(payload.size()));
    }
    ofs.flush();
    ofs.close();
    std::error_code ec;
    std::filesystem::rename(wal, dst, ec);
    if (ec) {
        std::filesystem::remove(dst, ec);
        ec.clear();
        std::filesystem::rename(wal, dst, ec);
    }
    return !ec;
}

std::vector<std::string> LibraryIndexDb::FilterModifiedPaths(
    const std::vector<std::string>& paths, const EntryMap& index) {
    const size_t n = paths.size();
    if (n == 0) {
        return {};
    }
    std::vector<u8> dirty(n, 1U);
    const size_t hw = std::clamp<size_t>(std::thread::hardware_concurrency(), 1U, 6U);
    const size_t workers = n >= 32U ? hw : 1U;
    std::vector<std::thread> threads;
    threads.reserve(workers);
    const size_t chunk = (n + workers - 1U) / workers;
    for (size_t w = 0; w < workers; ++w) {
        const size_t begin = w * chunk;
        const size_t end = (std::min)(begin + chunk, n);
        if (begin >= end) {
            break;
        }
        threads.emplace_back([&, begin, end] {
            for (size_t i = begin; i < end; ++i) {
                const auto it = index.find(paths[i]);
                if (it == index.end()) {
                    continue;
                }
                std::error_code ec;
                const auto fpath = std::filesystem::path(std::u8string_view(
                    reinterpret_cast<const char8_t*>(paths[i].data()), paths[i].size()));
                const u64 sz = std::filesystem::file_size(fpath, ec);
                if (ec || sz != it->second.file_size) {
                    continue;
                }
                const auto mt = static_cast<u64>(
                    std::filesystem::last_write_time(fpath, ec).time_since_epoch().count());
                if (!ec && mt == it->second.mtime) {
                    dirty[i] = 0U;
                }
            }
        });
    }
    for (auto& t : threads) {
        t.join();
    }
    std::vector<std::string> out;
    for (size_t i = 0; i < n; ++i) {
        if (dirty[i] != 0U) {
            out.push_back(paths[i]);
        }
    }
    return out;
}

QByteArray LibraryIndexDb::LoadIconWebP(u64 title_id) {
    if (title_id == 0) {
        return {};
    }
    QFile file(QString::fromStdString(Common::FS::PathToUTF8String(WebpIconPath(title_id))));
    if (!file.open(QFile::ReadOnly)) {
        return {};
    }
    return file.readAll();
}

bool LibraryIndexDb::SaveIconWebP(u64 title_id, const QByteArray& raw_icon_bytes) {
    if (title_id == 0 || raw_icon_bytes.isEmpty()) {
        return false;
    }
    QImage img;
    if (!img.loadFromData(raw_icon_bytes)) {
        return false;
    }
    QByteArray encoded;
    QBuffer buf(&encoded);
    buf.open(QIODevice::WriteOnly);
    if (!img.save(&buf, "WEBP", 82)) {
        encoded.clear();
        buf.seek(0);
        if (!img.save(&buf, "PNG")) {
            return false;
        }
    }
    const auto dst = WebpIconPath(title_id);
    void(Common::FS::CreateParentDirs(dst));
    auto tmp = dst;
    tmp += ".tmp";
    QFile out(QString::fromStdString(Common::FS::PathToUTF8String(tmp)));
    if (!out.open(QFile::WriteOnly | QFile::Truncate)) {
        return false;
    }
    const bool ok = out.write(encoded) == encoded.size() && out.flush();
    out.close();
    if (!ok) {
        out.remove();
        return false;
    }
    std::error_code ec;
    std::filesystem::rename(tmp, dst, ec);
    if (ec) {
        std::filesystem::remove(dst, ec);
        ec.clear();
        std::filesystem::rename(tmp, dst, ec);
    }
    return !ec;
}
