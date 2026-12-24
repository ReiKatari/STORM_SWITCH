// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "common/cheat_bundle.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <system_error>
#include <zlib.h>

#include "common/fs/fs.h"
#include "common/fs/path_util.h"
#include "common/logging.h"
#include "common/string_util.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace Common::CheatBundle {

namespace {

constexpr std::array<char, 4> kMagic{'S', 'T', 'C', 'H'};
constexpr u32 kVersion = 1;
constexpr size_t kHeaderSize = 16;
constexpr size_t kEntrySize = 20;

#pragma pack(push, 1)
struct BundleHeader {
    std::array<char, 4> magic;
    u32 version;
    u32 count;
    u32 reserved;
};

struct IndexEntry {
    u64 title_id;
    u32 offset;
    u32 comp_size;
    u32 raw_size;
};
#pragma pack(pop)

static_assert(sizeof(BundleHeader) == kHeaderSize);
static_assert(sizeof(IndexEntry) == kEntrySize);

std::mutex g_index_mutex;
std::filesystem::path g_loaded_path;
std::vector<IndexEntry> g_index;
bool g_index_loaded = false;

std::filesystem::path ExecutableDir() {
#ifdef _WIN32
    std::wstring buf(32768, L'\0');
    const DWORD len = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
    if (len > 0 && len < buf.size()) {
        buf.resize(len);
        return std::filesystem::path(buf).parent_path();
    }
#endif
    return {};
}

bool EnsureIndexLoadedLocked() {
    if (g_index_loaded) {
        return !g_index.empty() && !g_loaded_path.empty();
    }
    g_index_loaded = true;
    const std::filesystem::path path = FindBundlePath();
    if (path.empty()) {
        return false;
    }
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) {
        return false;
    }
    BundleHeader hdr{};
    ifs.read(reinterpret_cast<char*>(&hdr), sizeof(hdr));
    if (!ifs || hdr.magic != kMagic || hdr.version != kVersion || hdr.count == 0 ||
        hdr.count > 200'000U) {
        LOG_WARNING(Common, "Invalid cheats_bundle.szb header at {}",
                    Common::FS::PathToUTF8String(path));
        return false;
    }
    std::vector<IndexEntry> entries(hdr.count);
    ifs.read(reinterpret_cast<char*>(entries.data()),
             static_cast<std::streamsize>(entries.size() * sizeof(IndexEntry)));
    if (!ifs) {
        LOG_WARNING(Common, "Truncated cheats_bundle.szb index at {}",
                    Common::FS::PathToUTF8String(path));
        return false;
    }
    g_loaded_path = path;
    g_index = std::move(entries);
    LOG_INFO(Common, "Loaded offline cheats bundle: {} ({} titles)",
             Common::FS::PathToUTF8String(g_loaded_path), g_index.size());
    return true;
}

const IndexEntry* FindEntryLocked(u64 title_id) {
    const auto it = std::lower_bound(
        g_index.begin(), g_index.end(), title_id,
        [](const IndexEntry& e, u64 tid) { return e.title_id < tid; });
    if (it != g_index.end() && it->title_id == title_id) {
        return &(*it);
    }
    return nullptr;
}

std::string ReadEntryPayloadLocked(const IndexEntry& entry) {
    if (entry.comp_size == 0 || entry.raw_size == 0 || entry.raw_size > 16U * 1024U * 1024U) {
        return {};
    }
    std::ifstream ifs(g_loaded_path, std::ios::binary);
    if (!ifs) {
        return {};
    }
    ifs.seekg(static_cast<std::streamoff>(entry.offset), std::ios::beg);
    if (!ifs) {
        return {};
    }
    std::vector<Bytef> comp(entry.comp_size);
    ifs.read(reinterpret_cast<char*>(comp.data()), static_cast<std::streamsize>(comp.size()));
    if (!ifs) {
        return {};
    }
    std::string out(entry.raw_size, '\0');
    uLongf dest_len = entry.raw_size;
    const int zrc = uncompress(reinterpret_cast<Bytef*>(out.data()), &dest_len, comp.data(),
                               static_cast<uLong>(comp.size()));
    if (zrc != Z_OK) {
        LOG_WARNING(Common, "Failed to decompress cheats for {:016X} (zlib rc={})",
                    entry.title_id, zrc);
        return {};
    }
    out.resize(dest_len);
    return out;
}

std::string Trim(std::string_view sv) {
    while (!sv.empty() &&
           (sv.front() == ' ' || sv.front() == '\t' || sv.front() == '\r' || sv.front() == '\n')) {
        sv.remove_prefix(1);
    }
    while (!sv.empty() &&
           (sv.back() == ' ' || sv.back() == '\t' || sv.back() == '\r' || sv.back() == '\n')) {
        sv.remove_suffix(1);
    }
    return std::string(sv);
}

std::string NormalizeKey(std::string_view name) {
    std::string out;
    out.reserve(name.size());
    bool prev_space = false;
    for (unsigned char c : name) {
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            if (!prev_space && !out.empty()) {
                out.push_back(' ');
                prev_space = true;
            }
        } else {
            out.push_back(static_cast<char>(c >= 'A' && c <= 'Z' ? (c - 'A' + 'a') : c));
            prev_space = false;
        }
    }
    while (!out.empty() && out.back() == ' ') {
        out.pop_back();
    }
    return out;
}

std::vector<std::pair<std::string, std::string>> ParseCheatBlocks(const std::string& text) {
    std::vector<std::pair<std::string, std::string>> out;
    std::istringstream iss(text);
    std::string line;
    std::string cur_name;
    std::string cur_body;
    auto flush = [&]() {
        const std::string n = Trim(cur_name);
        const std::string b = Trim(cur_body);
        if (!n.empty() && !b.empty()) {
            out.emplace_back(n, b);
        }
        cur_name.clear();
        cur_body.clear();
    };
    while (std::getline(iss, line)) {
        const std::string t = Trim(line);
        if (t.empty() || t.front() == '#' || t.front() == ';' ||
            (t.size() >= 2 && t[0] == '/' && t[1] == '/')) {
            continue;
        }
        if (t.front() == '[') {
            const auto close = t.find(']');
            if (close != std::string::npos) {
                flush();
                cur_name = Trim(std::string_view(t).substr(1, close - 1));
                continue;
            }
        }
        if (!cur_name.empty()) {
            cur_body.append(t).push_back('\n');
        }
    }
    flush();
    return out;
}

} // namespace

std::filesystem::path FindBundlePath() {
    std::vector<std::filesystem::path> candidates;
    const auto exe_dir = ExecutableDir();
    if (!exe_dir.empty()) {
        candidates.push_back(exe_dir / "cheats" / "cheats_bundle.szb");
        candidates.push_back(exe_dir / "cheats_bundle.szb");
        candidates.push_back(exe_dir / ".." / "dist" / "cheats" / "cheats_bundle.szb");
    }
    const auto eden_dir = Common::FS::GetEdenPath(Common::FS::EdenPath::EdenDir);
    if (!eden_dir.empty()) {
        candidates.push_back(eden_dir / "cheats" / "cheats_bundle.szb");
        candidates.push_back(eden_dir / "cheats_bundle.szb");
    }
    std::error_code ec;
    candidates.push_back(std::filesystem::current_path(ec) / "dist" / "cheats" / "cheats_bundle.szb");
    candidates.push_back(std::filesystem::current_path(ec) / "cheats" / "cheats_bundle.szb");
    for (const auto& c : candidates) {
        if (!c.empty() && std::filesystem::is_regular_file(c, ec) &&
            std::filesystem::file_size(c, ec) >= kHeaderSize) {
            return c;
        }
    }
    return {};
}

bool HasCheatsForTitle(u64 title_id) {
    if (title_id == 0) {
        return false;
    }
    std::scoped_lock lk{g_index_mutex};
    if (!EnsureIndexLoadedLocked()) {
        return false;
    }
    if (FindEntryLocked(title_id) != nullptr) {
        return true;
    }
    if ((title_id >> 48) == 0x0400ULL) {
        const u64 sw1_tid = (0x0100ULL << 48) | (title_id & 0x0000FFFFFFFFFFFFULL);
        return FindEntryLocked(sw1_tid) != nullptr;
    }
    return false;
}

std::string ReadRawPayloadForTitle(u64 title_id) {
    if (title_id == 0) {
        return {};
    }
    std::scoped_lock lk{g_index_mutex};
    if (!EnsureIndexLoadedLocked()) {
        return {};
    }
    const IndexEntry* entry = FindEntryLocked(title_id);
    if (!entry && (title_id >> 48) == 0x0400ULL) {
        const u64 sw1_tid = (0x0100ULL << 48) | (title_id & 0x0000FFFFFFFFFFFFULL);
        entry = FindEntryLocked(sw1_tid);
    }
    return entry ? ReadEntryPayloadLocked(*entry) : std::string{};
}

ExtractedStats ExtractForTitle(u64 title_id, const std::filesystem::path& out_dir) {
    ExtractedStats stats{};
    const std::string payload = ReadRawPayloadForTitle(title_id);
    if (payload.empty()) {
        return stats;
    }
    std::error_code ec;
    std::filesystem::create_directories(out_dir, ec);

    std::map<std::string, std::string> by_bid;
    std::istringstream iss(payload);
    std::string line;
    std::string cur_bid;
    std::string cur_text;
    auto flush_bid = [&]() {
        if (cur_bid.size() == 16 && !cur_text.empty()) {
            by_bid[cur_bid] += cur_text;
        }
        cur_text.clear();
    };
    while (std::getline(iss, line)) {
        if (line.rfind("===BID:", 0) == 0) {
            flush_bid();
            cur_bid = Common::ToUpper(Trim(std::string_view(line).substr(7)));
            continue;
        }
        cur_text.append(line).push_back('\n');
    }
    flush_bid();

    for (const auto& [bid, body] : by_bid) {
        const auto dst = out_dir / (bid + ".txt");
        std::string existing;
        std::set<std::string> existing_keys;
        if (std::filesystem::is_regular_file(dst, ec)) {
            std::ifstream in(dst, std::ios::binary);
            std::ostringstream ss;
            ss << in.rdbuf();
            existing = ss.str();
            for (const auto& [en, _] : ParseCheatBlocks(existing)) {
                existing_keys.insert(NormalizeKey(en));
            }
        }
        std::string to_append;
        size_t added_here = 0;
        for (const auto& [cn, cb] : ParseCheatBlocks(body)) {
            const std::string k = NormalizeKey(cn);
            if (existing_keys.contains(k)) {
                continue;
            }
            existing_keys.insert(k);
            to_append.append("[").append(cn).append("]\n").append(cb).append("\n\n");
            ++added_here;
        }
        if (added_here == 0) {
            continue;
        }
        const auto tmp = dst.string() + ".tmp";
        {
            std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
            if (!out) {
                continue;
            }
            if (!existing.empty()) {
                out.write(existing.data(), static_cast<std::streamsize>(existing.size()));
                if (existing.back() != '\n') {
                    out.put('\n');
                }
                out.put('\n');
            }
            out.write(to_append.data(), static_cast<std::streamsize>(to_append.size()));
        }
        std::filesystem::rename(tmp, dst, ec);
        if (ec) {
            std::filesystem::remove(tmp, ec);
            continue;
        }
        ++stats.build_id_files_written;
        stats.cheats_added += added_here;
    }
    return stats;
}

} // namespace Common::CheatBundle
