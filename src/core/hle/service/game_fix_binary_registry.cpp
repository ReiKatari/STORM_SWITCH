// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/hle/service/game_fix_binary_registry.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <mutex>
#include <zlib.h>

#include "common/fs/path_util.h"
#include "common/logging.h"

namespace Core {
namespace {

#include "game_fix_profiles_bin.inc"

#pragma pack(push, 1)
struct SGFHeader {
    u32 magic{};
    u32 version{};
    u32 profile_count{};
    u32 index_count{};
    u32 index_offset{};
    u32 records_offset{};
    u32 crc32{};
    u32 total_size{};
};

struct SGFIndexEntry {
    u64 title_id{};
    u32 record_offset{};
    u32 reserved{};
};
#pragma pack(pop)

bool ReadU32(const u8*& p, const u8* end, u32& out) noexcept {
    if (static_cast<size_t>(end - p) < 4U) {
        return false;
    }
    std::memcpy(&out, p, 4U);
    p += 4U;
    return true;
}

bool ReadU64(const u8*& p, const u8* end, u64& out) noexcept {
    if (static_cast<size_t>(end - p) < 8U) {
        return false;
    }
    std::memcpy(&out, p, 8U);
    p += 8U;
    return true;
}

bool ReadStr(const u8*& p, const u8* end, std::string& out) {
    u32 len = 0;
    if (!ReadU32(p, end, len) || len > static_cast<u32>(end - p)) {
        return false;
    }
    out.assign(reinterpret_cast<const char*>(p), len);
    p += len;
    return true;
}

bool DecodeRecord(std::span<const u8> blob, u32 rel_offset, GameFixProfile& out) {
    SGFHeader hdr{};
    std::memcpy(&hdr, blob.data(), sizeof(hdr));
    const size_t start = static_cast<size_t>(hdr.records_offset) + rel_offset;
    if (start >= blob.size()) {
        return false;
    }
    const u8* p = blob.data() + start;
    const u8* end = blob.data() + blob.size();
    out = GameFixProfile{};
    if (!ReadU64(p, end, out.title_id) || !ReadStr(p, end, out.game_name) ||
        !ReadStr(p, end, out.issues_ru) || !ReadStr(p, end, out.issues_en) ||
        !ReadStr(p, end, out.fixes_ru) || !ReadStr(p, end, out.fixes_en)) {
        return false;
    }
    u32 ini_count = 0;
    if (!ReadU32(p, end, ini_count) || ini_count > 1024U) {
        return false;
    }
    out.ini_settings.reserve(ini_count);
    for (u32 i = 0; i < ini_count; ++i) {
        std::string k, v;
        if (!ReadStr(p, end, k) || !ReadStr(p, end, v)) {
            return false;
        }
        out.ini_settings.emplace(std::move(k), std::move(v));
    }
    u32 alt_count = 0;
    if (!ReadU32(p, end, alt_count) || alt_count > 256U) {
        return false;
    }
    out.alt_title_ids.reserve(alt_count);
    for (u32 i = 0; i < alt_count; ++i) {
        u64 alt_tid = 0;
        if (!ReadU64(p, end, alt_tid)) {
            return false;
        }
        out.alt_title_ids.push_back(alt_tid);
    }
    u32 vendor_count = 0;
    if (!ReadU32(p, end, vendor_count) || vendor_count > 32U) {
        return false;
    }
    for (u32 v = 0; v < vendor_count; ++v) {
        std::string vendor;
        u32 kv_count = 0;
        if (!ReadStr(p, end, vendor) || !ReadU32(p, end, kv_count) || kv_count > 256U) {
            return false;
        }
        std::unordered_map<std::string, std::string> vmap;
        vmap.reserve(kv_count);
        for (u32 i = 0; i < kv_count; ++i) {
            std::string k, val;
            if (!ReadStr(p, end, k) || !ReadStr(p, end, val)) {
                return false;
            }
            vmap.emplace(std::move(k), std::move(val));
        }
        out.vendor_overrides.emplace(std::move(vendor), std::move(vmap));
    }
    return true;
}

std::vector<u8> ReadExternalBinBytes() {
    const auto path = Common::FS::GetEdenPath(Common::FS::EdenPath::ConfigDir) /
                      "game_fix_profiles.bin";
    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs.is_open()) {
        return {};
    }
    const auto size = ifs.tellg();
    if (size <= static_cast<std::streamoff>(sizeof(SGFHeader)) || size > (16 << 20)) {
        return {};
    }
    ifs.seekg(0, std::ios::beg);
    std::vector<u8> bytes(static_cast<size_t>(size));
    ifs.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    return ifs ? bytes : std::vector<u8>{};
}

} // namespace

bool GameFixBinaryRegistry::ValidateBlob(std::span<const u8> blob) noexcept {
    if (blob.size() < sizeof(SGFHeader)) {
        return false;
    }
    SGFHeader hdr{};
    std::memcpy(&hdr, blob.data(), sizeof(hdr));
    if (hdr.magic != MAGIC || hdr.version != VERSION || hdr.total_size != blob.size() ||
        hdr.index_offset != sizeof(SGFHeader) ||
        hdr.records_offset < hdr.index_offset + hdr.index_count * sizeof(SGFIndexEntry) ||
        hdr.records_offset > blob.size()) {
        return false;
    }
    const u32 crc = static_cast<u32>(
        crc32(crc32(0L, Z_NULL, 0), blob.data() + sizeof(SGFHeader),
              static_cast<uInt>(blob.size() - sizeof(SGFHeader))));
    return crc == hdr.crc32;
}

std::optional<GameFixProfile> GameFixBinaryRegistry::FindByTitleId(std::span<const u8> blob,
                                                                   u64 title_id) {
    if (!ValidateBlob(blob)) {
        return std::nullopt;
    }
    SGFHeader hdr{};
    std::memcpy(&hdr, blob.data(), sizeof(hdr));
    const auto* entries = reinterpret_cast<const SGFIndexEntry*>(blob.data() + hdr.index_offset);
    size_t lo = 0;
    size_t hi = hdr.index_count;
    while (lo < hi) {
        const size_t mid = lo + (hi - lo) / 2U;
        if (entries[mid].title_id < title_id) {
            lo = mid + 1U;
        } else {
            hi = mid;
        }
    }
    if (lo < hdr.index_count && entries[lo].title_id == title_id) {
        GameFixProfile profile{};
        if (DecodeRecord(blob, entries[lo].record_offset, profile)) {
            return profile;
        }
    }
    return std::nullopt;
}

bool GameFixBinaryRegistry::LoadAll(std::span<const u8> blob,
                                    std::vector<GameFixProfile>& out_profiles) {
    if (!ValidateBlob(blob)) {
        return false;
    }
    SGFHeader hdr{};
    std::memcpy(&hdr, blob.data(), sizeof(hdr));
    const auto* entries = reinterpret_cast<const SGFIndexEntry*>(blob.data() + hdr.index_offset);
    std::vector<GameFixProfile> parsed;
    parsed.reserve(hdr.profile_count);
    std::vector<u32> seen_offsets;
    seen_offsets.reserve(hdr.profile_count);
    for (u32 i = 0; i < hdr.index_count; ++i) {
        const u32 off = entries[i].record_offset;
        if (std::find(seen_offsets.begin(), seen_offsets.end(), off) != seen_offsets.end()) {
            continue;
        }
        seen_offsets.push_back(off);
        GameFixProfile prof{};
        if (!DecodeRecord(blob, off, prof)) {
            return false;
        }
        parsed.push_back(std::move(prof));
    }
    out_profiles = std::move(parsed);
    return true;
}

std::optional<GameFixProfile> GameFixBinaryRegistry::FindExternalOrEmbedded(u64 title_id) {
    static std::mutex ext_mutex;
    static bool ext_loaded = false;
    static std::vector<u8> ext_blob;
    {
        std::scoped_lock lock{ext_mutex};
        if (!ext_loaded) {
            ext_loaded = true;
            auto candidate = ReadExternalBinBytes();
            if (!candidate.empty() && ValidateBlob(candidate)) {
                ext_blob = std::move(candidate);
            }
        }
        if (!ext_blob.empty()) {
            if (auto found = FindByTitleId(ext_blob, title_id)) {
                return found;
            }
        }
    }
    return FindByTitleId(std::span<const u8>(kGameFixProfilesBin, kGameFixProfilesBinSize), title_id);
}

bool GameFixBinaryRegistry::LoadEmbedded(std::vector<GameFixProfile>& out_profiles) {
    return LoadAll(std::span<const u8>(kGameFixProfilesBin, kGameFixProfilesBinSize), out_profiles);
}

bool GameFixBinaryRegistry::LoadExternalBinary(std::vector<GameFixProfile>& out_profiles) {
    const auto bytes = ReadExternalBinBytes();
    if (bytes.empty()) {
        return false;
    }
    return LoadAll(bytes, out_profiles);
}

} // namespace Core
